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

// -=- CursorShape.h
//
// Turns the cursor shapes Windows hands out (GDI icons, DXGI pointer
// shapes) into the RGBA images RFB sends. RFB can't invert the screen
// under a cursor, so inverting pixels become black and the cursor gets
// a white outline, which works on dark and light backgrounds alike.

#ifndef __RFB_WIN32_CURSOR_SHAPE_H__
#define __RFB_WIN32_CURSOR_SHAPE_H__

#include <stdint.h>

#include <vector>

#include <core/Rect.h>

namespace rfb {
  namespace win32 {

    struct CursorShape {
      int width, height;
      core::Point hotspot;
      std::vector<uint8_t> rgba;   // width * height * 4, not premultiplied

      CursorShape() : width(0), height(0) {}
      bool empty() const { return width <= 0 || height <= 0; }
    };

    // 1 bpp AND and XOR masks, each `height` rows of `pitch` bytes
    CursorShape cursorFromMasks(int width, int height, int pitch,
                                const uint8_t* andMask,
                                const uint8_t* xorMask,
                                const core::Point& hotspot);

    // 32 bpp BGRA with alpha
    CursorShape cursorFromColour(int width, int height, int pitch,
                                 const uint8_t* bgra,
                                 const core::Point& hotspot);

    // 32 bpp BGRX where the top byte is a mask: 0 shows the colour,
    // 0xff XORs the colour with the screen
    CursorShape cursorFromMaskedColour(int width, int height, int pitch,
                                       const uint8_t* bgrx,
                                       const core::Point& hotspot);

  };
};

#endif
