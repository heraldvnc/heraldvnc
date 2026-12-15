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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <gtest/gtest.h>

#include <rfb_win32/CursorShape.h>

using namespace rfb::win32;

static const uint8_t* pixel(const CursorShape& c, int x, int y)
{
  return c.rgba.data() + ((size_t)y * c.width + x) * 4;
}

static bool isRGBA(const CursorShape& c, int x, int y,
                   uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
  const uint8_t* p = pixel(c, x, y);
  return p[0] == r && p[1] == g && p[2] == b && p[3] == a;
}

TEST(CursorShape, masks)
{
  // 2x2, rows padded to 2 bytes. AND 0 = opaque (XOR picks black or
  // white), AND 1 + XOR 0 = transparent
  const uint8_t andMask[] = { 0x7f, 0, 0xff, 0 };  // (0,0) opaque
  const uint8_t xorMask[] = { 0x80, 0, 0x00, 0 };  // ... and white
  CursorShape c = cursorFromMasks(2, 2, 2, andMask, xorMask, {1, 1});

  ASSERT_EQ(c.width, 2);
  ASSERT_EQ(c.height, 2);
  EXPECT_EQ(c.hotspot, core::Point(1, 1));
  EXPECT_TRUE(isRGBA(c, 0, 0, 0xff, 0xff, 0xff, 0xff));
  EXPECT_TRUE(isRGBA(c, 1, 0, 0, 0, 0, 0));
  EXPECT_TRUE(isRGBA(c, 0, 1, 0, 0, 0, 0));
  EXPECT_TRUE(isRGBA(c, 1, 1, 0, 0, 0, 0));
}

TEST(CursorShape, masksInvertGetOutline)
{
  // One inverting pixel (AND 1, XOR 1) in a 1x1 cursor
  const uint8_t andMask[] = { 0x80 };
  const uint8_t xorMask[] = { 0x80 };
  CursorShape c = cursorFromMasks(1, 1, 1, andMask, xorMask, {0, 0});

  // Grows by one on each side, the hotspot moves with it
  ASSERT_EQ(c.width, 3);
  ASSERT_EQ(c.height, 3);
  EXPECT_EQ(c.hotspot, core::Point(1, 1));
  EXPECT_TRUE(isRGBA(c, 1, 1, 0, 0, 0, 0xff));
  for (int y = 0; y < 3; y++) {
    for (int x = 0; x < 3; x++) {
      if (x != 1 || y != 1) {
        EXPECT_TRUE(isRGBA(c, x, y, 0xff, 0xff, 0xff, 0xff));
      }
    }
  }
}

TEST(CursorShape, colour)
{
  // BGRA in, RGBA out, rows padded
  const uint8_t bgra[] = { 1, 2, 3, 4,  5, 6, 7, 8,  0, 0, 0, 0,
                           9, 10, 11, 12,  13, 14, 15, 16,  0, 0, 0, 0 };
  CursorShape c = cursorFromColour(2, 2, 12, bgra, {0, 1});

  ASSERT_EQ(c.width, 2);
  ASSERT_EQ(c.height, 2);
  EXPECT_EQ(c.hotspot, core::Point(0, 1));
  EXPECT_TRUE(isRGBA(c, 0, 0, 3, 2, 1, 4));
  EXPECT_TRUE(isRGBA(c, 1, 0, 7, 6, 5, 8));
  EXPECT_TRUE(isRGBA(c, 0, 1, 11, 10, 9, 12));
  EXPECT_TRUE(isRGBA(c, 1, 1, 15, 14, 13, 16));
}

TEST(CursorShape, maskedColour)
{
  // Mask 0: the colour as it is; mask 0xff with black: transparent
  const uint8_t bgrx[] = { 10, 20, 30, 0,  0, 0, 0, 0xff };
  CursorShape c = cursorFromMaskedColour(2, 1, 8, bgrx, {0, 0});

  ASSERT_EQ(c.width, 2);
  ASSERT_EQ(c.height, 1);
  EXPECT_TRUE(isRGBA(c, 0, 0, 30, 20, 10, 0xff));
  EXPECT_TRUE(isRGBA(c, 1, 0, 0, 0, 0, 0));
}

TEST(CursorShape, maskedColourInvertGetsOutline)
{
  // Mask 0xff with a colour inverts the screen
  const uint8_t bgrx[] = { 0xff, 0xff, 0xff, 0xff };
  CursorShape c = cursorFromMaskedColour(1, 1, 4, bgrx, {0, 0});

  ASSERT_EQ(c.width, 3);
  ASSERT_EQ(c.height, 3);
  EXPECT_EQ(c.hotspot, core::Point(1, 1));
  EXPECT_TRUE(isRGBA(c, 1, 1, 0, 0, 0, 0xff));
  EXPECT_TRUE(isRGBA(c, 0, 0, 0xff, 0xff, 0xff, 0xff));
}
