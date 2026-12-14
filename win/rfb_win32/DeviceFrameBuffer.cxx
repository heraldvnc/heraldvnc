/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
 * Copyright 2014-2017 Pierre Ossman for Cendio AB
 * Copyright 2026 Mike Brady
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

// -=- DeviceFrameBuffer.cxx
//
// The DeviceFrameBuffer class encapsulates the pixel data of the system
// display.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <vector>

#include <core/LogWriter.h>
#include <core/i18n.h>

#include <rfb_win32/CursorShape.h>
#include <rfb_win32/DeviceFrameBuffer.h>
#include <rfb_win32/DeviceContext.h>
#include <rfb_win32/IconInfo.h>

#include <rfb/VNCServer.h>

using namespace core;
using namespace rfb;
using namespace win32;

static LogWriter vlog("DeviceFrameBuffer");

BoolParameter DeviceFrameBuffer::useCaptureBlt("UseCaptureBlt",
  _("Use a slower capture method that ensures that alpha blended "
    "windows will appear correctly"),
  true);


// -=- DeviceFrameBuffer class

DeviceFrameBuffer::DeviceFrameBuffer(HDC deviceContext, const Rect& wRect)
  : DIBSectionBuffer(deviceContext), device(deviceContext),
    ignoreGrabErrors(false), externalSource(false)
{

  // -=- Firstly, let's check that the device has suitable capabilities

  int capabilities = GetDeviceCaps(device, RASTERCAPS);
  if (!(capabilities & RC_BITBLT)) {
    throw std::invalid_argument("Device does not support BitBlt");
  }
  if (!(capabilities & RC_DI_BITMAP)) {
    throw std::invalid_argument("Device does not support GetDIBits");
  }
  /*
  if (GetDeviceCaps(device, PLANES) != 1) {
    throw std::invalid_argument("Device does not support planar displays");
  }
  */

  // -=- Get the display dimensions and pixel format

  // Get the display dimensions
  deviceCoords = DeviceContext::getClipBox(device);
  if (!wRect.is_empty())
    deviceCoords = wRect.translate(deviceCoords.tl);
  int w = deviceCoords.width();
  int h = deviceCoords.height();

  // Any width: DIBSectionBuffer pads each row to four bytes, which is all
  // an odd width needs (the rightmost column used to be dropped)

  // Configure the underlying DIB to match the device
  initBuffer(DeviceContext::getPF(device), w, h);
}

DeviceFrameBuffer::~DeviceFrameBuffer() {
}


#ifndef CAPTUREBLT
#define CAPTUREBLT 0x40000000
#endif

void
DeviceFrameBuffer::grabRect(const Rect &rect) {
  if (externalSource)
    return;

  BitmapDC tmpDC(device, bitmap);

  // Map the rectangle coords from VNC Desktop-relative to device relative - usually (0,0)
  Point src = desktopToDevice(rect.tl);

  if (!::BitBlt(tmpDC, rect.tl.x, rect.tl.y,
                rect.width(), rect.height(), device, src.x, src.y,
                useCaptureBlt ? (CAPTUREBLT | SRCCOPY) : SRCCOPY)) {
    if (ignoreGrabErrors)
      vlog.debug("BitBlt failed:%ld", GetLastError());
    else
      throw core::win32_error("BitBlt", GetLastError());
  }
}

void
DeviceFrameBuffer::grabRegion(const Region &rgn) {
  std::vector<Rect> rects;
  std::vector<Rect>::const_iterator i;
  rgn.get_rects(&rects);
  for(i=rects.begin(); i!=rects.end(); i++) {
    grabRect(*i);
  }
  ::GdiFlush();
}


void DeviceFrameBuffer::setCursor(HCURSOR hCursor, VNCServer* server)
{
  // - If hCursor is null then there is no cursor - clear the old one

  if (hCursor == nullptr) {
    server->setCursor(0, 0, {}, nullptr);
    return;
  }

  try {

    int width, height;
    std::vector<uint8_t> buffer;

    // - Get the size and other details about the cursor.

    IconInfo iconInfo((HICON)hCursor);

    BITMAP maskInfo;
    if (!GetObject(iconInfo.hbmMask, sizeof(BITMAP), &maskInfo))
      throw core::win32_error("GetObject", GetLastError());
    if (maskInfo.bmPlanes != 1)
      throw std::invalid_argument("Unsupported multi-plane cursor");
    if (maskInfo.bmBitsPixel != 1)
      throw std::invalid_argument("Unsupported cursor mask format");

    width = maskInfo.bmWidth;
    height = maskInfo.bmHeight;
    if (!iconInfo.hbmColor)
      height /= 2;
    // Any program can make a cursor; keep its size sane
    if ((width <= 0) || (height <= 0) || (width > 1024) || (height > 1024))
      throw std::invalid_argument("Unsupported cursor size");

    // The buffer is sized from the mask, the colour is read from its own
    // bitmap: they must be the same size
    if (iconInfo.hbmColor) {
      BITMAP colourInfo;
      if (!GetObject(iconInfo.hbmColor, sizeof(BITMAP), &colourInfo))
        throw core::win32_error("GetObject", GetLastError());
      if ((colourInfo.bmWidth != width) || (colourInfo.bmHeight != height))
        throw std::invalid_argument("Cursor colour and mask differ in size");
    }

    buffer.resize(width * height * 4);

    Point hotspot(iconInfo.xHotspot, iconInfo.yHotspot);

    if (iconInfo.hbmColor) {
      // Colour cursor

      BITMAPV5HEADER bi;
      BitmapDC dc(device, iconInfo.hbmColor);

      memset(&bi, 0, sizeof(BITMAPV5HEADER));

      bi.bV5Size        = sizeof(BITMAPV5HEADER);
      bi.bV5Width       = width;
      bi.bV5Height      = -height; // Negative for top-down
      bi.bV5Planes      = 1;
      bi.bV5BitCount    = 32;
      bi.bV5Compression = BI_BITFIELDS;
      bi.bV5RedMask     = 0x000000FF;
      bi.bV5GreenMask   = 0x0000FF00;
      bi.bV5BlueMask    = 0x00FF0000;
      bi.bV5AlphaMask   = 0xFF000000;

      if (!GetDIBits(dc, iconInfo.hbmColor, 0, height,
                     buffer.data(), (LPBITMAPINFO)&bi, DIB_RGB_COLORS))
        throw core::win32_error("GetDIBits", GetLastError());

      // We may not get the RGBA order we want, so shuffle things around
      int ridx, gidx, bidx, aidx;

      ridx = __builtin_ffs(bi.bV5RedMask) / 8;
      gidx = __builtin_ffs(bi.bV5GreenMask) / 8;
      bidx = __builtin_ffs(bi.bV5BlueMask) / 8;
      // Usually not set properly
      aidx = 6 - ridx - gidx - bidx;

      if ((bi.bV5RedMask != ((unsigned)0xff << ridx*8)) ||
          (bi.bV5GreenMask != ((unsigned)0xff << gidx*8)) ||
          (bi.bV5BlueMask != ((unsigned)0xff << bidx*8)))
        throw std::invalid_argument("Unsupported cursor color format");

      uint8_t* rwbuffer = buffer.data();
      for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
          uint8_t r, g, b, a;

          r = rwbuffer[ridx];
          g = rwbuffer[gidx];
          b = rwbuffer[bidx];
          a = rwbuffer[aidx];

          rwbuffer[0] = r;
          rwbuffer[1] = g;
          rwbuffer[2] = b;
          rwbuffer[3] = a;

          rwbuffer += 4;
        }
      }
    } else {
      // B/W cursor

      std::vector<uint8_t> mask(maskInfo.bmWidthBytes * maskInfo.bmHeight);
      uint8_t* andMask = mask.data();
      uint8_t* xorMask = mask.data() + height * maskInfo.bmWidthBytes;

      if (!GetBitmapBits(iconInfo.hbmMask,
                         maskInfo.bmWidthBytes * maskInfo.bmHeight, mask.data()))
        throw core::win32_error("GetBitmapBits", GetLastError());

      CursorShape c = cursorFromMasks(width, height, maskInfo.bmWidthBytes,
                                      andMask, xorMask, hotspot);
      width = c.width;
      height = c.height;
      hotspot = c.hotspot;
      buffer.swap(c.rgba);
    }

    server->setCursor(width, height, hotspot, buffer.data());

  } catch (std::exception& e) {
    vlog.error("%s", e.what());
  }
}
