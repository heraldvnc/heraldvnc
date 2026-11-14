/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
 * Copyright 2014-2017 Pierre Ossman for Cendio AB
 * Copyright 2026 ArmorySoft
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

// -=- CursorShape.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>

#include <rfb_win32/CursorShape.h>

using namespace core;
using namespace rfb::win32;

// Draws a white outline around every visible pixel, growing the cursor
// by one pixel on each side
static void addOutline(CursorShape& c)
{
  int width = c.width + 2;
  std::vector<uint8_t> outline((size_t)width * (c.height + 2) * 4, 0);

  // Pass 1, outline everything
  const uint8_t* in = c.rgba.data();
  uint8_t* out = outline.data() + width*4 + 4;
  for (int y = 0; y < c.height; y++) {
    for (int x = 0; x < c.width; x++) {
      // Visible pixel?
      if (in[3] > 0) {
        // Outline above...
        memset(out - width*4 - 4, 0xff, 4 * 3);
        // ...besides...
        memset(out - 4, 0xff, 4 * 3);
        // ...and below
        memset(out + width*4 - 4, 0xff, 4 * 3);
      }
      in += 4;
      out += 4;
    }
    // outline is slightly larger
    out += 2*4;
  }

  // Pass 2, overwrite with actual cursor
  in = c.rgba.data();
  out = outline.data() + width*4 + 4;
  for (int y = 0; y < c.height; y++) {
    for (int x = 0; x < c.width; x++) {
      if (in[3] > 0)
        memcpy(out, in, 4);
      in += 4;
      out += 4;
    }
    out += 2*4;
  }

  c.width += 2;
  c.height += 2;
  c.hotspot.x += 1;
  c.hotspot.y += 1;
  c.rgba.swap(outline);
}

static CursorShape newShape(int width, int height, const Point& hotspot)
{
  CursorShape c;

  c.width = width;
  c.height = height;
  c.hotspot = hotspot;
  c.rgba.assign((size_t)width * height * 4, 0);
  return c;
}

CursorShape rfb::win32::cursorFromMasks(int width, int height, int pitch,
                                        const uint8_t* andMask,
                                        const uint8_t* xorMask,
                                        const Point& hotspot)
{
  CursorShape c = newShape(width, height, hotspot);
  bool doOutline = false;

  uint8_t* rwbuffer = c.rgba.data();
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      int byte_ = y * pitch + x / 8;
      int bit = 7 - x % 8;

      if (!(andMask[byte_] & (1 << bit))) {
        // Valid pixel, so make it opaque
        rwbuffer[3] = 0xff;

        // Black or white?
        if (xorMask[byte_] & (1 << bit))
          rwbuffer[0] = rwbuffer[1] = rwbuffer[2] = 0xff;
        else
          rwbuffer[0] = rwbuffer[1] = rwbuffer[2] = 0;
      } else if (xorMask[byte_] & (1 << bit)) {
        // Replace any XORed pixels with black, because RFB doesn't support
        // XORing of cursors.  XORing is used for the I-beam cursor, which is most
        // often used over a white background, but also sometimes over a black
        // background.  We set the XOR'd pixels to black, then draw a white outline
        // around the whole cursor.

        rwbuffer[0] = rwbuffer[1] = rwbuffer[2] = 0;
        rwbuffer[3] = 0xff;

        doOutline = true;
      }
      // Otherwise a transparent pixel

      rwbuffer += 4;
    }
  }

  if (doOutline)
    addOutline(c);

  return c;
}

CursorShape rfb::win32::cursorFromColour(int width, int height, int pitch,
                                         const uint8_t* bgra,
                                         const Point& hotspot)
{
  CursorShape c = newShape(width, height, hotspot);

  uint8_t* out = c.rgba.data();
  for (int y = 0; y < height; y++) {
    const uint8_t* in = bgra + (size_t)y * pitch;
    for (int x = 0; x < width; x++) {
      out[0] = in[2];
      out[1] = in[1];
      out[2] = in[0];
      out[3] = in[3];
      in += 4;
      out += 4;
    }
  }

  return c;
}

CursorShape rfb::win32::cursorFromMaskedColour(int width, int height,
                                               int pitch,
                                               const uint8_t* bgrx,
                                               const Point& hotspot)
{
  CursorShape c = newShape(width, height, hotspot);
  bool doOutline = false;

  uint8_t* out = c.rgba.data();
  for (int y = 0; y < height; y++) {
    const uint8_t* in = bgrx + (size_t)y * pitch;
    for (int x = 0; x < width; x++) {
      if (in[3] == 0) {
        // Shown as it is
        out[0] = in[2];
        out[1] = in[1];
        out[2] = in[0];
        out[3] = 0xff;
      } else if (in[0] || in[1] || in[2]) {
        // XORed with the screen: black with an outline, as above
        out[0] = out[1] = out[2] = 0;
        out[3] = 0xff;
        doOutline = true;
      }
      // Otherwise XOR with zero, i.e. transparent
      in += 4;
      out += 4;
    }
  }

  if (doOutline)
    addOutline(c);

  return c;
}
