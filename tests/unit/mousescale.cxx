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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <gtest/gtest.h>

#include <rfb_win32/MouseScale.h>

using rfb::win32::absoluteMouseCoord;

// What Windows does with a MOUSEEVENTF_ABSOLUTE value
static int toPixel(int value, int size)
{
  return (int)(((long long)value * size) >> 16);
}

TEST(MouseScale, everyPixelMapsToItself)
{
  for (int size : {640, 1024, 1280, 1366, 1920, 2256, 2560, 2736, 3840, 7680}) {
    for (int pos = 0; pos < size; pos++) {
      int v = absoluteMouseCoord(pos, size);
      ASSERT_GE(v, 0);
      ASSERT_LE(v, 65535);
      ASSERT_EQ(toPixel(v, size), pos) << "size " << size;
    }
  }
}

TEST(MouseScale, oldFormulaFellShort)
{
  // The Surface Pro's 2736 wide panel: x 105 came out as 104
  int size = 2736, pos = 105;
  EXPECT_EQ(toPixel((pos * 65535) / (size - 1), size), 104);
  EXPECT_EQ(toPixel(absoluteMouseCoord(pos, size), size), 105);
}

TEST(MouseScale, edges)
{
  EXPECT_EQ(absoluteMouseCoord(0, 1920), 0);
  EXPECT_EQ(absoluteMouseCoord(-5, 1920), 0);
  EXPECT_EQ(absoluteMouseCoord(1919, 1920), 65502);
  EXPECT_EQ(absoluteMouseCoord(5000, 1920), 65535);
  EXPECT_EQ(absoluteMouseCoord(10, 0), 0);
  EXPECT_EQ(absoluteMouseCoord(0, 1), 0);
}
