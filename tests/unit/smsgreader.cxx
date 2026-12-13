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

#include <string.h>

#include <deque>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <rdr/BufferedInStream.h>
#include <rfb/Exception.h>
#include <rfb/SMsgHandler.h>
#include <rfb/SMsgReader.h>
#include <rfb/clipboardTypes.h>
#include <rfb/msgTypes.h>

// Data that arrives in pieces, as from a socket: what has been fed so far
class TrickleStream : public rdr::BufferedInStream {
public:
  void feed(const std::vector<uint8_t>& data) {
    pending.insert(pending.end(), data.begin(), data.end());
  }
private:
  bool fillBuffer() override {
    size_t n = pending.size() < availSpace() ? pending.size() : availSpace();
    if (n == 0)
      return false;
    for (size_t i = 0; i < n; i++)
      *(uint8_t*)end++ = pending[i];
    pending.erase(pending.begin(), pending.begin() + n);
    return true;
  }
  std::deque<uint8_t> pending;
};

class Handler : public rfb::SMsgHandler {
public:
  void clientInit(bool) override {}
  void setPixelFormat(const rfb::PixelFormat&) override {}
  void setEncodings(int, const int32_t*) override {}
  void framebufferUpdateRequest(const core::Rect&, bool) override {}
  void setDesktopSize(int, int, const rfb::ScreenSet&) override {}
  void fence(uint32_t, unsigned, const uint8_t[]) override {}
  void enableContinuousUpdates(bool, int, int, int, int) override {}
  void keyEvent(uint32_t keysym, uint32_t, bool) override {
    keys.push_back(keysym);
  }
  void pointerEvent(const core::Point&, uint16_t) override {}
  void clientCutText(const char* str) override { texts.push_back(str); }
  void clipboardCaps(uint32_t, const uint32_t*) override {}
  void clipboardRequest(uint32_t) override {}
  void clipboardPeek() override {}
  void clipboardNotify(uint32_t) override {}
  void clipboardProvide(uint32_t, const size_t*,
                        const uint8_t* const*) override {}

  std::vector<uint32_t> keys;
  std::vector<std::string> texts;
};

static std::vector<uint8_t> u32(uint32_t v)
{
  return {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8),
          (uint8_t)v};
}

static std::vector<uint8_t> cutTextHeader(uint32_t len)
{
  std::vector<uint8_t> m = {rfb::msgTypeClientCutText, 0, 0, 0};
  std::vector<uint8_t> l = u32(len);
  m.insert(m.end(), l.begin(), l.end());
  return m;
}

static std::vector<uint8_t> keyEvent(uint32_t keysym)
{
  std::vector<uint8_t> m = {rfb::msgTypeKeyEvent, 1, 0, 0};
  std::vector<uint8_t> k = u32(keysym);
  m.insert(m.end(), k.begin(), k.end());
  return m;
}

// Reads every message there is so far
static void readAll(rfb::SMsgReader& r)
{
  while (r.readMsg())
    ;
}

TEST(SMsgReader, cutTextIsRead)
{
  TrickleStream is;
  Handler h;
  rfb::SMsgReader r(&h, &is);

  is.feed(cutTextHeader(5));
  is.feed({'h', 'e', 'l', 'l', 'o'});
  readAll(r);
  ASSERT_EQ(h.texts.size(), 1u);
  EXPECT_EQ(h.texts[0], "hello");
}

TEST(SMsgReader, tooLargeCutTextIsDrainedAsItComes)
{
  TrickleStream is;
  Handler h;
  rfb::SMsgReader r(&h, &is);
  const size_t len = 1024 * 1024;  // MaxCutText is 256 KiB

  is.feed(cutTextHeader(len));
  is.feed(std::vector<uint8_t>(1000, 'x'));
  // Not waiting for all of it: what came so far is gone already
  EXPECT_FALSE(r.readMsg());
  EXPECT_EQ(is.avail(), 0u);

  for (size_t sent = 1000; sent < len; sent += 64 * 1024) {
    size_t n = len - sent < 64 * 1024 ? len - sent : 64 * 1024;
    is.feed(std::vector<uint8_t>(n, 'x'));
    readAll(r);
  }
  // Nothing of it was taken, and the next message is read as one
  is.feed(keyEvent(0x61));
  readAll(r);
  EXPECT_TRUE(h.texts.empty());
  ASSERT_EQ(h.keys.size(), 1u);
  EXPECT_EQ(h.keys[0], 0x61u);
}

TEST(SMsgReader, tooLargeExtendedClipboardIsDrained)
{
  TrickleStream is;
  Handler h;
  rfb::SMsgReader r(&h, &is);
  const uint32_t len = 512 * 1024;

  // The extended form: the length negated
  is.feed(cutTextHeader(0u - len));
  is.feed(std::vector<uint8_t>(len, 0));
  is.feed(keyEvent(0x62));
  readAll(r);
  ASSERT_EQ(h.keys.size(), 1u);
  EXPECT_EQ(h.keys[0], 0x62u);
}

TEST(SMsgReader, theMostNegativeLengthIsRefused)
{
  TrickleStream is;
  Handler h;
  rfb::SMsgReader r(&h, &is);

  is.feed(cutTextHeader(0x80000000));
  EXPECT_THROW(readAll(r), rfb::protocol_error);
}

TEST(SMsgReader, clipboardNeedingAZlibDictionaryIsRefused)
{
  TrickleStream is;
  Handler h;
  rfb::SMsgReader r(&h, &is);
  // A valid zlib header asking for a preset dictionary: this used to
  // keep the reader busy for ever
  const std::vector<uint8_t> z = {0x78, 0x20, 0, 0, 0, 1, 'x', 'x', 'x'};

  is.feed(cutTextHeader(0u - (4 + z.size())));
  is.feed(u32(rfb::clipboardProvide | rfb::clipboardUTF8));
  is.feed(z);
  EXPECT_THROW(readAll(r), std::runtime_error);
}
