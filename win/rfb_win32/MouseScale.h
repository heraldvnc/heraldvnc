/* Copyright 2026 ArmorySoft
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

// -=- MouseScale.h
//
// Pixel positions to the 0-65535 range of MOUSEEVENTF_ABSOLUTE, so that
// Windows' own conversion back (pixel = value * size / 65536, rounded
// down) lands on the same pixel

#ifndef __RFB_WIN32_MOUSESCALE_H__
#define __RFB_WIN32_MOUSESCALE_H__

namespace rfb {
  namespace win32 {

    // pos is 0 to size-1 along a display (or the virtual desktop) of
    // size pixels. Rounding up brings every pixel back to itself. The
    // old pos * 65535 / (size - 1), rounded down, put about 2 % of the
    // positions on a 2736 pixel wide display one pixel short, and left
    // a few pixels out of reach altogether
    inline int absoluteMouseCoord(int pos, int size)
    {
      if (size <= 0 || pos <= 0)
        return 0;
      long long v = ((long long)pos * 65536 + size - 1) / size;
      return v > 65535 ? 65535 : (int)v;
    }

  }
}

#endif
