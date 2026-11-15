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

// Client messages straight into SMsgReader, arriving in pieces of
// varying size as they would from a socket, so that messages split at
// every point (and the clipboard drain) get exercised. The first byte
// sets the piece size.

#include <stdint.h>
#include <stdlib.h>

#include <deque>
#include <stdexcept>

#include <rdr/BufferedInStream.h>
#include <rfb/SMsgHandler.h>
#include <rfb/SMsgReader.h>

namespace {

  // What has arrived so far
  class TrickleStream : public rdr::BufferedInStream {
  public:
    void feed(const uint8_t* data, size_t len) {
      pending.insert(pending.end(), data, data + len);
    }
  private:
    bool fillBuffer() override {
      size_t n = pending.size() < availSpace() ? pending.size()
                                               : availSpace();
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
    void keyEvent(uint32_t, uint32_t, bool) override {}
    void pointerEvent(const core::Point&, uint16_t) override {}
    void clientCutText(const char*) override {}
    void clipboardCaps(uint32_t, const uint32_t*) override {}
    void clipboardRequest(uint32_t) override {}
    void clipboardPeek() override {}
    void clipboardNotify(uint32_t) override {}
    void clipboardProvide(uint32_t flags, const size_t* lengths,
                          const uint8_t* const* data) override {
      // Touch what we were given, so that a bad length shows. There is
      // an entry for each format set in flags, and only those.
      volatile uint8_t sum = 0;
      int n = 0;
      for (int i = 0; i < 16; i++) {
        if (!(flags & (1 << i)))
          continue;
        if (lengths[n])
          sum ^= data[n][lengths[n] - 1];
        n++;
      }
      (void)sum;
    }
  };

}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
  if (size < 1)
    return 0;

  size_t piece = (data[0] % 64) + 1;
  data++;
  size--;

  TrickleStream is;
  Handler h;
  rfb::SMsgReader reader(&h, &is);

  try {
    for (size_t sent = 0; sent < size; sent += piece) {
      is.feed(data + sent, size - sent < piece ? size - sent : piece);
      while (reader.readMsg())
        ;
    }
  } catch (std::exception&) {
    // Refusing a bad message is what it should do
  }
  return 0;
}
