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

// The screen's frame buffer keeps every column, an odd width included
// (HV-DSP-2): the rightmost one used to be dropped.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>

#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

#include <rfb_win32/DeviceFrameBuffer.h>

using namespace rfb::win32;

namespace {

// A memory device of the given size and depth, with no display needed;
// its rightmost column is set (all bits), the rest left clear
class Device {
public:
  Device(int w, int h, int bpp) : width(w), height(h) {
    struct {
      BITMAPINFOHEADER h;
      DWORD masks[3];
    } bi = {};
    void* bits;

    dc = CreateCompatibleDC(nullptr);
    if (!dc)
      throw std::runtime_error("CreateCompatibleDC");
    bi.h.biSize = sizeof(bi.h);
    bi.h.biWidth = w;
    bi.h.biHeight = -h;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = bpp;
    bi.h.biCompression = BI_RGB;
    bitmap = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits,
                              nullptr, 0);
    if (!bitmap) {
      DeleteDC(dc);
      throw std::runtime_error("CreateDIBSection");
    }
    old = SelectObject(dc, bitmap);
    // Rows are padded to four bytes
    int stride = ((w * bpp / 8) + 3) & ~3;
    uint8_t* p = (uint8_t*)bits;
    memset(p, 0, stride * h);
    for (int y = 0; y < h; y++)
      memset(p + y * stride + (w - 1) * bpp / 8, 0xff, bpp / 8);
    GdiFlush();
  }
  ~Device() {
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
  }
  HDC dc;
  int width, height;
private:
  HBITMAP bitmap;
  HGDIOBJ old;
};

// One pixel of the frame buffer, as bytes in its own format
std::vector<uint8_t> pixel(DeviceFrameBuffer& fb, int x, int y)
{
  std::vector<uint8_t> out(fb.getPF().bpp / 8);
  fb.getImage(out.data(), {x, y, x + 1, y + 1});
  return out;
}

bool set(const std::vector<uint8_t>& p)
{
  for (uint8_t b : p)
    if (b)
      return true;
  return false;
}

}

class OddWidth : public ::testing::TestWithParam<int> {};

TEST_P(OddWidth, keepsTheRightmostColumn)
{
  Device dev(101, 7, GetParam());
  DeviceFrameBuffer fb(dev.dc);
  ASSERT_EQ(fb.width(), 101);
  ASSERT_EQ(fb.height(), 7);
  fb.grabRect(fb.getRect());
  for (int y : {0, 3, 6}) {
    EXPECT_TRUE(set(pixel(fb, 100, y))) << "row " << y;
    EXPECT_FALSE(set(pixel(fb, 99, y))) << "row " << y;
  }
}

TEST_P(OddWidth, evenWidthsAreUnchanged)
{
  Device dev(100, 7, GetParam());
  DeviceFrameBuffer fb(dev.dc);
  ASSERT_EQ(fb.width(), 100);
  fb.grabRect(fb.getRect());
  EXPECT_TRUE(set(pixel(fb, 99, 2)));
  EXPECT_FALSE(set(pixel(fb, 98, 2)));
}

// 32 bpp: rows are four-byte aligned anyway; 16 bpp: an odd width needs
// the row padding
INSTANTIATE_TEST_SUITE_P(Depths, OddWidth, ::testing::Values(32, 16));

TEST(OddWidthArea, aSubRectangleKeepsItsWidth)
{
  Device dev(200, 20, 32);
  DeviceFrameBuffer fb(dev.dc, {0, 0, 101, 10});
  EXPECT_EQ(fb.width(), 101);
  EXPECT_EQ(fb.height(), 10);
}
