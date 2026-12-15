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

// Pixel buffer lifetime in SDisplay: a failing device or grab must
// never leave the server with a freed buffer, and nothing is freed twice.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdexcept>

#include <gtest/gtest.h>

#include <rfb/AccessRights.h>
#include <rfb/VNCServer.h>
#include <rfb_win32/SDisplay.h>

using namespace rfb;
using namespace rfb::win32;

// Counts the live and freed fake buffers of one test
struct Counts {
  int alive = 0;
  int freed = 0;
};

// A memory DC with a 32 bpp DIB of the given size, so that no display
// is needed
class FakeDevice : public DeviceContext {
public:
  FakeDevice(int w, int h) : bitmap(nullptr), old(nullptr) {
    BITMAPINFO bi = {};
    void* bits;

    dc = CreateCompatibleDC(nullptr);
    if (!dc)
      throw std::runtime_error("CreateCompatibleDC");

    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    bitmap = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap) {
      DeleteDC(dc);
      throw std::runtime_error("CreateDIBSection");
    }
    old = SelectObject(dc, bitmap);
  }
  ~FakeDevice() {
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
  }
private:
  HBITMAP bitmap;
  HGDIOBJ old;
};

class FakeBuffer : public DeviceFrameBuffer {
public:
  FakeBuffer(HDC dc, bool failGrab_, Counts* counts_)
    : DeviceFrameBuffer(dc), failGrab(failGrab_), counts(counts_) {
    counts->alive++;
  }
  ~FakeBuffer() {
    counts->alive--;
    counts->freed++;
  }
  void grabRegion(const core::Region& rgn) override {
    if (failGrab)
      throw std::runtime_error("grab failed");
    DeviceFrameBuffer::grabRegion(rgn);
  }
private:
  bool failGrab;
  Counts* counts;
};

// Records what the display tells the server
class FakeServer : public VNCServer {
public:
  FakeServer(Counts* counts_) : pb(nullptr), aliveAtSet(0),
                                closed(0), counts(counts_) {}

  void setPixelBuffer(PixelBuffer* pb_, const ScreenSet&) override {
    setPixelBuffer(pb_);
  }
  void setPixelBuffer(PixelBuffer* pb_) override {
    pb = pb_;
    aliveAtSet = counts->alive;
  }
  const PixelBuffer* getPixelBuffer() const override { return pb; }
  void closeClients(const char*) override { closed++; }

  void add_changed(const core::Region&) override {}
  void add_copied(const core::Region&, const core::Point&) override {}
  bool addSocket(network::Socket*, bool, AccessRights) override {
    return false;
  }
  void removeSocket(network::Socket*) override {}
  void getSockets(std::list<network::Socket*>*) override {}
  void processSocketReadEvent(network::Socket*) override {}
  void processSocketWriteEvent(network::Socket*) override {}
  void blockUpdates() override {}
  void unblockUpdates() override {}
  uint64_t getMsc() override { return 0; }
  void queueMsc(uint64_t) override {}
  void setFrameRateLimit(int) override {}
  void setScreenLayout(const ScreenSet&) override {}
  void requestClipboard() override {}
  void announceClipboard(bool) override {}
  void sendClipboardData(const char*) override {}
  void bell() override {}
  void approveConnection(SConnection*, bool, const char*) override {}
  SConnection* getConnection(network::Socket*) override {
    return nullptr;
  }
  SConnection* getConnectionById(uint64_t) override { return nullptr; }
  void setCursor(int, int, const core::Point&, const uint8_t*) override {}
  void setCursorPos(const core::Point&, bool) override {}
  void setName(const char*) override {}
  void setLEDState(unsigned int) override {}

  PixelBuffer* pb;
  int aliveAtSet;   // live buffers when the last buffer was set
  int closed;
private:
  Counts* counts;
};

// SDisplay with fake devices, and access to its internals
class TestDisplay : public SDisplay {
public:
  TestDisplay(Counts* counts_) : width(64), height(48),
                                 failDevice(false), failBuffer(false),
                                 failGrab(false), counts(counts_) {}

  DeviceContext* createDevice() override {
    if (failDevice)
      throw std::runtime_error("device failed");
    return new FakeDevice(width, height);
  }
  DeviceFrameBuffer* createPixelBuffer(DeviceContext& dc) override {
    if (failBuffer)
      throw std::runtime_error("buffer failed");
    return new FakeBuffer(dc, failGrab, counts);
  }

  using SDisplay::recreatePixelBuffer;
  using SDisplay::stopCore;
  using SDisplay::pb;
  using SDisplay::pixelBufferFailed;

  int width, height;
  bool failDevice, failBuffer, failGrab;
private:
  Counts* counts;
};

class SDisplayTest : public ::testing::Test {
protected:
  void SetUp() override {
    display = new TestDisplay(&counts);
    server = new FakeServer(&counts);
    display->init(server);
  }
  void TearDown() override {
    delete display;
    delete server;
    // Every buffer is freed, and none twice
    EXPECT_EQ(counts.alive, 0);
  }

  Counts counts;
  TestDisplay* display;
  FakeServer* server;
};

TEST_F(SDisplayTest, create)
{
  display->recreatePixelBuffer(true);

  ASSERT_NE(display->pb, nullptr);
  EXPECT_EQ(server->pb, display->pb);
  EXPECT_EQ(display->pb->width(), 64);
  EXPECT_EQ(display->pb->height(), 48);
  EXPECT_EQ(counts.alive, 1);
}

TEST_F(SDisplayTest, replaceSetsNewBeforeFreeingOld)
{
  PixelBuffer* first;

  display->recreatePixelBuffer(true);
  first = display->pb;

  display->width = 80;
  display->recreatePixelBuffer();

  EXPECT_NE(display->pb, first);
  EXPECT_EQ(server->pb, display->pb);
  // The old buffer still existed when the server got the new one
  EXPECT_EQ(server->aliveAtSet, 2);
  EXPECT_EQ(counts.alive, 1);
  EXPECT_EQ(counts.freed, 1);
}

TEST_F(SDisplayTest, unchangedKeepsBuffer)
{
  PixelBuffer* first;

  display->recreatePixelBuffer(true);
  first = display->pb;

  display->recreatePixelBuffer();

  EXPECT_EQ(display->pb, first);
  EXPECT_EQ(counts.freed, 0);
}

TEST_F(SDisplayTest, stopCoreKeepsBuffer)
{
  PixelBuffer* first;

  display->recreatePixelBuffer(true);
  first = display->pb;

  display->stopCore();

  // The server may still use it until the display is stopped
  EXPECT_EQ(display->pb, first);
  EXPECT_EQ(server->pb, first);
  EXPECT_EQ(counts.freed, 0);
}

TEST_F(SDisplayTest, deviceFailureKeepsOld)
{
  PixelBuffer* first;

  display->recreatePixelBuffer(true);
  first = display->pb;

  display->failDevice = true;
  EXPECT_THROW(display->recreatePixelBuffer(true), std::runtime_error);

  EXPECT_EQ(display->pb, first);
  EXPECT_EQ(server->pb, first);
  EXPECT_EQ(counts.alive, 1);
  EXPECT_EQ(counts.freed, 0);
}

TEST_F(SDisplayTest, bufferFailureKeepsOld)
{
  PixelBuffer* first;

  display->recreatePixelBuffer(true);
  first = display->pb;

  display->failBuffer = true;
  EXPECT_THROW(display->recreatePixelBuffer(true), std::runtime_error);

  EXPECT_EQ(display->pb, first);
  EXPECT_EQ(server->pb, first);
  EXPECT_EQ(counts.alive, 1);
}

TEST_F(SDisplayTest, grabFailureKeepsOld)
{
  PixelBuffer* first;

  display->recreatePixelBuffer(true);
  first = display->pb;

  display->failGrab = true;
  EXPECT_THROW(display->recreatePixelBuffer(true), std::runtime_error);

  EXPECT_EQ(display->pb, first);
  EXPECT_EQ(server->pb, first);
  // The half-made buffer is freed once
  EXPECT_EQ(counts.alive, 1);
  EXPECT_EQ(counts.freed, 1);
}

TEST_F(SDisplayTest, firstFailureLeavesNoBuffer)
{
  display->failGrab = true;
  EXPECT_THROW(display->recreatePixelBuffer(true), std::runtime_error);

  EXPECT_EQ(display->pb, nullptr);
  EXPECT_EQ(server->pb, nullptr);
  EXPECT_EQ(counts.alive, 0);
}

TEST_F(SDisplayTest, displayChangeFailureIsCaught)
{
  PixelBuffer* first;

  display->recreatePixelBuffer(true);
  first = display->pb;

  display->width = 80;
  display->failBuffer = true;
  EXPECT_NO_THROW(display->notifyDisplayEvent(
    WMMonitor::Notifier::DisplaySizeChanged));

  EXPECT_EQ(display->pb, first);
  EXPECT_EQ(server->pb, first);
  // The next update restarts the core
  EXPECT_TRUE(display->pixelBufferFailed);

  display->failBuffer = false;
  display->notifyDisplayEvent(WMMonitor::Notifier::DisplaySizeChanged);

  EXPECT_NE(display->pb, first);
  EXPECT_FALSE(display->pixelBufferFailed);
  EXPECT_EQ(counts.alive, 1);
}

TEST_F(SDisplayTest, pointerWithoutBuffer)
{
  EXPECT_NO_THROW(display->pointerEvent({10, 10}, 0));
}

TEST(SDisplay, destroyWithoutServer)
{
  Counts counts;
  FakeServer server(&counts);
  TestDisplay* display = new TestDisplay(&counts);

  display->init(&server);
  display->recreatePixelBuffer(true);

  // The server goes first, as when VNCServerST is torn down
  display->init(nullptr);
  delete display;

  EXPECT_EQ(counts.alive, 0);
  EXPECT_EQ(counts.freed, 1);
}
