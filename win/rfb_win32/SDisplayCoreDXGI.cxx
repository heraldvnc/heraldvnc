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
#include <rfb/VNCServer.h>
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
    pointerReported(false), pointerVisible(false), pointerTime(0),
    pointerOwner(0),
    pointerMoved(false), pointerShapeChanged(false), signalled(false),
    sentVisible(false), rotated(false), thread(nullptr)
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
    if (rotated)
      throw std::runtime_error("DXGI: a display is turned in a way this "
                               "core doesn't handle");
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

  // Whatever comes in from now on needs a new wake-up
  signalled = false;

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
}

void SDisplayCoreDXGI::flushCursor(VNCServer* server)
{
  std::lock_guard<std::mutex> lock(mutex);

  if (pointerShapeChanged || (pointerVisible != sentVisible)) {
    if (!pointerVisible)
      server->setCursor(0, 0, {}, nullptr);
    else if (!pointerShape.empty())
      server->setCursor(pointerShape.width, pointerShape.height,
                        pointerShape.hotspot, pointerShape.rgba.data());
    sentVisible = pointerVisible;
    pointerShapeChanged = false;
  }

  if (pointerMoved) {
    // From screen to desktop coordinates
    server->setCursorPos(pointerPos.translate(screenRect.tl.negate()),
                         false);
    pointerMoved = false;
  }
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
      switch (dd.Rotation) {
      case DXGI_MODE_ROTATION_UNSPECIFIED:
      case DXGI_MODE_ROTATION_IDENTITY:
        o.rotation = DXGI_MODE_ROTATION_IDENTITY;
        break;
      case DXGI_MODE_ROTATION_ROTATE90:
      case DXGI_MODE_ROTATION_ROTATE180:
      case DXGI_MODE_ROTATION_ROTATE270:
        o.rotation = dd.Rotation;
        vlog.debug("%ls is rotated (%d)", desc.DeviceName, o.rotation);
        break;
      default:
        vlog.info("DXGI: %ls is turned in an unknown way (%d)",
                  desc.DeviceName, (int)dd.Rotation);
        rotated = true;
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

// A rectangle of a rotated output's frame, where it shows on the output
// (as Microsoft's Desktop Duplication sample turns its dirty rects)
static Rect turnRect(const Rect& r, int rotation, int w, int h)
{
  switch (rotation) {
  case DXGI_MODE_ROTATION_ROTATE90:
    return {w - r.br.y, r.tl.x, w - r.tl.y, r.br.x};
  case DXGI_MODE_ROTATION_ROTATE180:
    return {w - r.br.x, h - r.br.y, w - r.tl.x, h - r.tl.y};
  case DXGI_MODE_ROTATION_ROTATE270:
    return {r.tl.y, h - r.br.x, r.br.y, h - r.tl.x};
  default:
    return r;
  }
}

void SDisplayCoreDXGI::copyRect(const uint8_t* src, int srcStride,
                                const Output& o, const Rect& r)
{
  int w = o.rect.width(), h = o.rect.height();
  // Where it shows, clipped to what we capture
  Rect s = turnRect(r, o.rotation, w, h).translate(o.rect.tl)
             .intersect(screenRect);
  const uint8_t* from;
  uint8_t* to;

  if (s.is_empty())
    return;

  to = back.data() + (size_t)(s.tl.y - screenRect.tl.y) * backStride +
       (s.tl.x - screenRect.tl.x) * 4;

  if (o.rotation == DXGI_MODE_ROTATION_IDENTITY) {
    from = src + (size_t)(s.tl.y - o.rect.tl.y) * srcStride +
           (s.tl.x - o.rect.tl.x) * 4;
    for (int y = 0; y < s.height(); y++)
      memcpy(to + (size_t)y * backStride, from + (size_t)y * srcStride,
             s.width() * 4);
  } else {
    // Each pixel of a row of the output is a step through the frame:
    // down or up a column, or back along a row
    int x0 = s.tl.x - o.rect.tl.x;
    for (int y = 0; y < s.height(); y++) {
      int oy = s.tl.y - o.rect.tl.y + y;
      int sx, sy;
      ptrdiff_t step;
      switch (o.rotation) {
      case DXGI_MODE_ROTATION_ROTATE90:
        sx = oy; sy = w - 1 - x0; step = -(ptrdiff_t)srcStride;
        break;
      case DXGI_MODE_ROTATION_ROTATE180:
        sx = w - 1 - x0; sy = h - 1 - oy; step = -4;
        break;
      default:  // DXGI_MODE_ROTATION_ROTATE270
        sx = h - 1 - oy; sy = x0; step = srcStride;
        break;
      }
      from = src + (ptrdiff_t)sy * srcStride + (ptrdiff_t)sx * 4;
      uint32_t* row = (uint32_t*)(to + (size_t)y * backStride);
      for (int x = 0; x < s.width(); x++, from += step)
        memcpy(&row[x], from, 4);
    }
  }

  changed.assign_union(Region(s));
}

void SDisplayCoreDXGI::readPointerShape(Output& o, unsigned size)
{
  DXGI_OUTDUPL_POINTER_SHAPE_INFO info;
  CursorShape shape;
  UINT needed;
  HRESULT hr;

  shapeBuffer.resize(size);
  hr = o.dup->GetFramePointerShape(size, shapeBuffer.data(), &needed, &info);
  if (FAILED(hr)) {
    vlog.error("GetFramePointerShape failed: 0x%08lx", hr);
    return;
  }

  Point hotspot(info.HotSpot.x, info.HotSpot.y);
  switch (info.Type) {
  case DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME:
    // The AND mask, then the XOR mask
    // Each row has Width bits of each mask, in Pitch bytes
    if (info.Height < 2 || (size_t)info.Pitch * info.Height > needed ||
        info.Width > (UINT)info.Pitch * 8)
      return;
    shape = cursorFromMasks(info.Width, info.Height / 2, info.Pitch,
                            shapeBuffer.data(),
                            shapeBuffer.data() +
                              (size_t)info.Pitch * (info.Height / 2),
                            hotspot);
    break;
  case DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR:
  case DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR:
    if (((size_t)info.Pitch * info.Height > needed) ||
        (info.Pitch < info.Width * 4))
      return;
    if (info.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR)
      shape = cursorFromColour(info.Width, info.Height, info.Pitch,
                               shapeBuffer.data(), hotspot);
    else
      shape = cursorFromMaskedColour(info.Width, info.Height, info.Pitch,
                                     shapeBuffer.data(), hotspot);
    break;
  default:
    vlog.error("Unknown DXGI pointer shape type %u", info.Type);
    return;
  }

  vlog.debug("Pointer shape %dx%d, type %u", shape.width, shape.height,
             info.Type);

  std::lock_guard<std::mutex> lock(mutex);
  pointerShape = std::move(shape);
  pointerShapeChanged = true;
}

// Returns false if the output was lost (desktop switch, mode change)
bool SDisplayCoreDXGI::captureFrame(size_t index, unsigned timeoutMs)
{
  Output& o = outputs[index];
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

  // Every output reports the pointer, but only the one it is on says
  // that it's visible. Ignore the others, and a stale report from a
  // second output while the pointer moves between them.
  if (fi.LastMouseUpdateTime.QuadPart) {
    std::lock_guard<std::mutex> lock(mutex);
    bool visible = fi.PointerPosition.Visible;
    bool update = true;

    if (!pointerReported) {
      vlog.info("Taking the cursor from DXGI");
      pointerReported = true;
    }

    if (!visible && (pointerOwner != index))
      update = false;
    if (visible && pointerVisible && (pointerOwner != index) &&
        (pointerTime > fi.LastMouseUpdateTime.QuadPart))
      update = false;

    if (update) {
      Point pos(o.rect.tl.x + fi.PointerPosition.Position.x,
                o.rect.tl.y + fi.PointerPosition.Position.y);
      POINT cur;
      // Which way DXGI turns the position on a rotated output isn't
      // documented; Windows' own is right either way
      if ((o.rotation != DXGI_MODE_ROTATION_IDENTITY) && GetCursorPos(&cur))
        pos = Point(cur.x, cur.y);
      if (visible != pointerVisible)
        vlog.debug("Pointer %s on output %d", visible ? "shown" : "hidden",
                   (int)index);
      if ((pos != pointerPos) || (visible != pointerVisible))
        pointerMoved = true;
      pointerPos = pos;
      pointerVisible = visible;
      pointerTime = fi.LastMouseUpdateTime.QuadPart;
      pointerOwner = index;
    }
  }

  if (fi.PointerShapeBufferSize)
    readPointerShape(o, fi.PointerShapeBufferSize);

  // Only the pointer changed: no pixels
  if (!fi.LastPresentTime.QuadPart && !o.fresh) {
    release(res);
    o.dup->ReleaseFrame();
    return true;
  }

  if (o.fresh) {
    // The whole frame, which is turned against the output when that is
    // rotated by a quarter
    if ((o.rotation == DXGI_MODE_ROTATION_ROTATE90) ||
        (o.rotation == DXGI_MODE_ROTATION_ROTATE270))
      rects.push_back({0, 0, o.rect.height(), o.rect.width()});
    else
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

// Wakes SDisplay when there is something new to flush
void SDisplayCoreDXGI::signalChanges(ULONGLONG* signalledAt)
{
  bool gotChanges;

  {
    std::lock_guard<std::mutex> lock(mutex);
    bool pending = !changed.is_empty() || pointerMoved ||
                   pointerShapeChanged;
    gotChanges = pending && !signalled;
    // In case SDisplay skipped a flush (e.g. while restarting), don't
    // keep changes waiting forever
    if (pending && signalled &&
        (GetTickCount64() - *signalledAt) > 50)
      gotChanges = true;
    if (gotChanges) {
      signalled = true;
      *signalledAt = GetTickCount64();
    }
  }
  if (gotChanges)
    SetEvent(display->getUpdateEvent());
}

void SDisplayCoreDXGI::threadMain()
{
  bool open = true;
  ULONGLONG signalledAt = 0;

  // Duplication only works from a thread on the input desktop
  changeDesktop();

  while (WaitForSingleObject(stopEvent, 0) == WAIT_TIMEOUT) {
    bool lost;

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
        // Retrying won't help until the display changes again; SDisplay
        // starts another core meanwhile
        if (rotated) {
          SetEvent(display->getUpdateEvent());
          WaitForSingleObject(stopEvent, INFINITE);
          break;
        }
        WaitForSingleObject(stopEvent, 100);
        continue;
      }
      vlog.debug("Duplicating %d output(s)", (int)outputs.size());
      open = true;
    }

    // With several outputs, take turns with short waits. Tell SDisplay
    // after each one, so that a change on one output doesn't wait for
    // the next one's wait to run out.
    lost = false;
    for (size_t i = 0; i < outputs.size(); i++) {
      if (!captureFrame(i, outputs.size() == 1 ? 100 : 10))
        lost = true;
      signalChanges(&signalledAt);
      if (lost)
        break;
    }

    if (lost) {
      vlog.debug("Lost the desktop, duplicating again");
      open = false;
    }
  }
}
