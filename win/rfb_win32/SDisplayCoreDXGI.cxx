/* Copyright 2026 Mike Brady
 *
 * This is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This software is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this software; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307,
 * USA.
 */

// -=- SDisplayCoreDXGI.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>

#include <stdexcept>

#include <d3d11.h>
#include <dxgi1_2.h>

#include <core/LogWriter.h>

#include <rfb/PixelFormat.h>
#include <rfb_win32/SDisplayCoreDXGI.h>
#include <rfb_win32/Service.h>

using namespace core;
using namespace rfb;
using namespace rfb::win32;

static LogWriter vlog("SDisplayCoreDXGI");

// The layout DXGI duplicates into (DXGI_FORMAT_B8G8R8A8_UNORM)
static const PixelFormat dxgiPF(32, 24, false, true, 255, 255, 255, 16, 8, 0);

template<class T> static void release(T*& p)
{
  if (p) {
    p->Release();
    p = nullptr;
  }
}

SDisplayCoreDXGI::SDisplayCoreDXGI(SDisplay* d, UpdateTracker* ut)
  : display(d), updateTracker(ut), backStride(0), reopen(false),
    signalled(false), thread(nullptr)
{
  DeviceFrameBuffer* pb;

  // We copy straight into the pixel buffer, so it must match
  pb = display->pixelBuffer();
  if (pb && pb->getPF() != dxgiPF)
    throw std::runtime_error("DXGI: the pixel buffer is not 32 bpp BGRX");

  // Fail here, on the caller's (input) desktop, so that it can fall
  // back to another method
  if (!openOutputs()) {
    closeOutputs();
    throw std::runtime_error("DXGI Desktop Duplication is not available");
  }

  stopEvent.h = CreateEvent(nullptr, TRUE, FALSE, nullptr);
  thread = new std::thread(&SDisplayCoreDXGI::threadMain, this);
}

SDisplayCoreDXGI::~SDisplayCoreDXGI()
{
  if (thread) {
    SetEvent(stopEvent);
    thread->join();
    delete thread;
  }
  closeOutputs();
}

void SDisplayCoreDXGI::setScreenRect(const Rect& screenRect_)
{
  std::lock_guard<std::mutex> lock(mutex);

  vlog.debug("setScreenRect");
  screenRect = screenRect_;
  backStride = screenRect.width() * 4;
  back.assign((size_t)backStride * screenRect.height(), 0);
  changed.clear();
  signalled = false;
  // Start over, so that every output sends a whole frame first
  reopen = true;
}

void SDisplayCoreDXGI::flushUpdates()
{
  std::lock_guard<std::mutex> lock(mutex);
  DeviceFrameBuffer* pb;
  std::vector<Rect> rects;

  if (changed.is_empty())
    return;

  pb = display->pixelBuffer();
  if (!pb)
    return;

  // The back buffer covers screenRect; the pixel buffer is in desktop
  // coordinates (screenRect moved to 0,0, and maybe a column narrower)
  changed.get_rects(&rects);
  for (const Rect& r : rects) {
    Rect d = r.translate(screenRect.tl.negate()).intersect(pb->getRect());
    uint8_t* dst;
    const uint8_t* src;
    int stride;

    if (d.is_empty())
      continue;

    dst = pb->getBufferRW(d, &stride);
    src = back.data() + (size_t)d.tl.y * backStride + d.tl.x * 4;
    for (int y = 0; y < d.height(); y++)
      memcpy(dst + (size_t)y * stride * 4, src + (size_t)y * backStride,
             d.width() * 4);
    pb->commitBufferRW(d);
  }

  updateTracker->add_changed(changed);
  changed.clear();
  signalled = false;
}

bool SDisplayCoreDXGI::openOutputs()
{
  IDXGIFactory1* factory = nullptr;
  HRESULT hr;

  hr = CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&factory);
  if (FAILED(hr)) {
    vlog.error("CreateDXGIFactory1 failed: 0x%08lx", hr);
    return false;
  }

  for (UINT a = 0; ; a++) {
    IDXGIAdapter1* adapter = nullptr;

    if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND)
      break;

    for (UINT k = 0; ; k++) {
      IDXGIOutput* out = nullptr;
      DXGI_OUTPUT_DESC desc;
      DXGI_OUTDUPL_DESC dd;
      Output o = {};

      if (adapter->EnumOutputs(k, &out) == DXGI_ERROR_NOT_FOUND)
        break;
      out->GetDesc(&desc);
      if (!desc.AttachedToDesktop) {
        release(out);
        continue;
      }
      hr = out->QueryInterface(__uuidof(IDXGIOutput1), (void**)&o.output);
      release(out);
      if (FAILED(hr))
        goto fail;

      hr = D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0,
                             nullptr, 0, D3D11_SDK_VERSION, &o.device,
                             nullptr, &o.context);
      if (FAILED(hr)) {
        vlog.error("D3D11CreateDevice failed: 0x%08lx", hr);
        goto fail;
      }

      hr = o.output->DuplicateOutput(o.device, &o.dup);
      if (FAILED(hr)) {
        vlog.debug("DuplicateOutput(%ls) failed: 0x%08lx",
                   desc.DeviceName, hr);
        goto fail;
      }

      o.dup->GetDesc(&dd);
      if ((dd.Rotation != DXGI_MODE_ROTATION_IDENTITY) &&
          (dd.Rotation != DXGI_MODE_ROTATION_UNSPECIFIED)) {
        vlog.error("DXGI: %ls is rotated, which isn't supported",
                   desc.DeviceName);
        goto fail;
      }

      o.rect = {desc.DesktopCoordinates.left, desc.DesktopCoordinates.top,
                desc.DesktopCoordinates.right,
                desc.DesktopCoordinates.bottom};
      o.systemMemory = dd.DesktopImageInSystemMemory;
      o.fresh = true;
      vlog.debug("Duplicating %ls (%d,%d %dx%d)%s", desc.DeviceName,
                 o.rect.tl.x, o.rect.tl.y, o.rect.width(), o.rect.height(),
                 o.systemMemory ? " in system memory" : "");
      outputs.push_back(o);
      continue;

    fail:
      release(o.dup);
      release(o.context);
      release(o.device);
      release(o.output);
      release(adapter);
      release(factory);
      return false;
    }

    release(adapter);
  }

  release(factory);

  // All of them or nothing: a missing output would never be updated
  return !outputs.empty();
}

void SDisplayCoreDXGI::closeOutputs()
{
  for (Output& o : outputs) {
    release(o.staging);
    release(o.dup);
    release(o.context);
    release(o.device);
    release(o.output);
  }
  outputs.clear();
}

void SDisplayCoreDXGI::copyRect(const uint8_t* src, int srcStride,
                                const Output& o, const Rect& r)
{
  // r is relative to the output; clip it to what we capture
  Rect s = r.translate(o.rect.tl).intersect(screenRect);
  const uint8_t* from;
  uint8_t* to;

  if (s.is_empty())
    return;

  from = src + (size_t)(s.tl.y - o.rect.tl.y) * srcStride +
         (s.tl.x - o.rect.tl.x) * 4;
  to = back.data() + (size_t)(s.tl.y - screenRect.tl.y) * backStride +
       (s.tl.x - screenRect.tl.x) * 4;
  for (int y = 0; y < s.height(); y++)
    memcpy(to + (size_t)y * backStride, from + (size_t)y * srcStride,
           s.width() * 4);

  changed.assign_union(Region(s));
}

// Returns false if the output was lost (desktop switch, mode change)
bool SDisplayCoreDXGI::captureFrame(Output& o, unsigned timeoutMs)
{
  DXGI_OUTDUPL_FRAME_INFO fi;
  IDXGIResource* res = nullptr;
  std::vector<Rect> rects;
  HRESULT hr;

  hr = o.dup->AcquireNextFrame(timeoutMs, &fi, &res);
  if (hr == DXGI_ERROR_WAIT_TIMEOUT)
    return true;
  if (FAILED(hr)) {
    vlog.debug("AcquireNextFrame failed: 0x%08lx", hr);
    return false;
  }

  // Only the pointer changed: nothing for us
  if (!fi.LastPresentTime.QuadPart && !o.fresh) {
    release(res);
    o.dup->ReleaseFrame();
    return true;
  }

  if (o.fresh) {
    rects.push_back({0, 0, o.rect.width(), o.rect.height()});
  } else if (fi.TotalMetadataBufferSize) {
    std::vector<uint8_t> meta(fi.TotalMetadataBufferSize);
    UINT size;

    // FIXME: Move rects become plain changes for now: the destination
    //        is read from the new frame. Sending them as CopyRect needs
    //        hardware that reports them to test with.
    if (SUCCEEDED(o.dup->GetFrameMoveRects(meta.size(),
                    (DXGI_OUTDUPL_MOVE_RECT*)meta.data(), &size))) {
      DXGI_OUTDUPL_MOVE_RECT* m = (DXGI_OUTDUPL_MOVE_RECT*)meta.data();
      for (UINT i = 0; i < size / sizeof(*m); i++)
        rects.push_back({m[i].DestinationRect.left, m[i].DestinationRect.top,
                         m[i].DestinationRect.right,
                         m[i].DestinationRect.bottom});
    }
    if (SUCCEEDED(o.dup->GetFrameDirtyRects(meta.size(), (RECT*)meta.data(),
                                            &size))) {
      RECT* d = (RECT*)meta.data();
      for (UINT i = 0; i < size / sizeof(*d); i++)
        rects.push_back({d[i].left, d[i].top, d[i].right, d[i].bottom});
    }
  }

  if (!rects.empty()) {
    if (o.systemMemory) {
      DXGI_MAPPED_RECT map;
      hr = o.dup->MapDesktopSurface(&map);
      if (SUCCEEDED(hr)) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const Rect& r : rects)
          copyRect(map.pBits, map.Pitch, o, r);
        o.dup->UnMapDesktopSurface();
      } else {
        vlog.error("MapDesktopSurface failed: 0x%08lx", hr);
      }
    } else {
      ID3D11Texture2D* tex = nullptr;
      D3D11_MAPPED_SUBRESOURCE map;

      hr = res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex);
      if (SUCCEEDED(hr) && !o.staging) {
        D3D11_TEXTURE2D_DESC td;
        tex->GetDesc(&td);
        td.Usage = D3D11_USAGE_STAGING;
        td.BindFlags = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        td.MiscFlags = 0;
        hr = o.device->CreateTexture2D(&td, nullptr, &o.staging);
      }
      if (SUCCEEDED(hr)) {
        // Only the changed parts go through the staging texture
        for (const Rect& r : rects) {
          D3D11_BOX box = {(UINT)r.tl.x, (UINT)r.tl.y, 0,
                           (UINT)r.br.x, (UINT)r.br.y, 1};
          o.context->CopySubresourceRegion(o.staging, 0, r.tl.x, r.tl.y, 0,
                                           tex, 0, &box);
        }
        hr = o.context->Map(o.staging, 0, D3D11_MAP_READ, 0, &map);
      }
      if (SUCCEEDED(hr)) {
        std::lock_guard<std::mutex> lock(mutex);
        for (const Rect& r : rects)
          copyRect((const uint8_t*)map.pData, map.RowPitch, o, r);
        o.context->Unmap(o.staging, 0);
      } else {
        vlog.error("Reading a DXGI frame failed: 0x%08lx", hr);
      }
      release(tex);
    }
  }

  o.fresh = false;
  release(res);
  o.dup->ReleaseFrame();
  return true;
}

void SDisplayCoreDXGI::threadMain()
{
  bool open = true;
  ULONGLONG signalledAt = 0;

  // Duplication only works from a thread on the input desktop
  changeDesktop();

  while (WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT) {
    bool lost, gotChanges;

    {
      std::lock_guard<std::mutex> lock(mutex);
      if (reopen) {
        reopen = false;
        open = false;
      }
    }

    if (!open) {
      closeOutputs();
      // Follows UAC and the lock screen when we're allowed to (SYSTEM);
      // as a normal user this keeps failing until the desktop is back
      changeDesktop();
      if (!openOutputs()) {
        closeOutputs();
        WaitForSingleObject(stopEvent, 100);
        continue;
      }
      vlog.debug("Duplicating %d output(s)", (int)outputs.size());
      open = true;
    }

    // With several outputs, take turns with short waits
    lost = false;
    for (Output& o : outputs) {
      if (!captureFrame(o, outputs.size() == 1 ? 100 : 10)) {
        lost = true;
        break;
      }
    }

    {
      std::lock_guard<std::mutex> lock(mutex);
      gotChanges = !changed.is_empty() && !signalled;
      // In case SDisplay skipped a flush (e.g. while restarting), don't
      // keep changes waiting forever
      if (!changed.is_empty() && signalled &&
          (GetTickCount64() - signalledAt) > 50)
        gotChanges = true;
      if (gotChanges) {
        signalled = true;
        signalledAt = GetTickCount64();
      }
    }
    if (gotChanges)
      SetEvent(display->getUpdateEvent());

    if (lost) {
      vlog.debug("Lost the desktop, duplicating again");
      open = false;
    }
  }
}
