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
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301,
 * USA.
 */

// The viewer's side of RFB as a hostile server sees it: everything the
// server sends goes through the real CConnection, CMsgReader and
// DecodeManager, with every decoder the viewer has (Raw, CopyRect, RRE,
// Hextile, Tight with JPEG, ZRLE), the pseudo-encodings (cursors, desktop
// sizes, LEDs, fences, extended clipboard) and the audio messages.
//
// The first input byte picks the start: even, the handshake is done for
// the target (no security, a 64x48 32-bit screen) and the rest is server
// messages; odd, the rest is the whole stream from the version on, so the
// version, security type list, security result and ServerInit are read
// too. Screens above 2048x2048 are refused, as libFuzzer would otherwise
// stop at the size of the framebuffer rather than at a bug.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <stdexcept>
#include <vector>

#include <core/Configuration.h>
#include <core/LogWriter.h>
#include <core/Logger_stdio.h>

#include <rdr/MemInStream.h>
#include <rdr/MemOutStream.h>

#include <rfb/CConnection.h>
#include <rfb/PixelBuffer.h>
#include <rfb/PixelFormat.h>
#include <rfb/Security.h>
#include <rfb/ServerParams.h>

namespace {

  const int MaxSide = 2048;

  class Viewer : public rfb::CConnection {
  public:
    Viewer() {}

    void initDone() override {
      check(server.width(), server.height());
      setFramebuffer(new rfb::ManagedPixelBuffer(server.pf(),
                                                 server.width(),
                                                 server.height()));
    }
    void setDesktopSize(int w, int h) override {
      check(w, h);
      rfb::CConnection::setDesktopSize(w, h);
    }
    void setExtendedDesktopSize(unsigned reason, unsigned result,
                                int w, int h,
                                const rfb::ScreenSet& layout) override {
      check(w, h);
      rfb::CConnection::setExtendedDesktopSize(reason, result, w, h,
                                               layout);
    }
    // As the viewer does: a new framebuffer at the server's new size
    void resizeFramebuffer() override {
      setFramebuffer(new rfb::ManagedPixelBuffer(server.pf(),
                                                 server.width(),
                                                 server.height()));
    }
    void bell() override {}
    void getUserPasswd(std::string* user, std::string* password) override {
      if (user)
        *user = "fuzz";
      if (password)
        *password = "password";
    }
    bool verifyCertificate(unsigned int, const uint8_t*, size_t) override {
      return true;
    }
    bool verifyHostKey(const uint8_t*, size_t, const char*) override {
      return true;
    }

  private:
    static void check(int w, int h) {
      if (w > MaxSide || h > MaxSide)
        throw std::runtime_error("screen too large for the fuzzer");
    }
  };

  // What the target answers for the server when it does the handshake
  std::vector<uint8_t> handshake()
  {
    rdr::MemOutStream os;
    os.writeBytes((const uint8_t*)"RFB 003.008\n", 12);
    os.writeU8(1);
    os.writeU8(rfb::secTypeNone);
    os.writeU32(rfb::secResultOK);
    // ServerInit: 64x48, 32 bits true colour, "fuzz"
    os.writeU16(64);
    os.writeU16(48);
    uint8_t pf[16] = { 32, 24, 0, 1, 0, 255, 0, 255, 0, 255,
                       16, 8, 0, 0, 0, 0 };
    os.writeBytes(pf, sizeof(pf));
    os.writeU32(4);
    os.writeBytes((const uint8_t*)"fuzz", 4);
    return std::vector<uint8_t>(os.data(), os.data() + os.length());
  }

}

extern "C" int LLVMFuzzerInitialize(int* /*argc*/, char*** /*argv*/)
{
  // No security but None, so that nothing waits for a person
  core::Configuration::setParam("SecurityTypes", "None");
  if (getenv("FUZZ_LOG")) {
    core::initStdIOLoggers();
    core::LogWriter::setLogParams("*:stderr:100");
  }
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
  if (size < 1)
    return 0;

  std::vector<uint8_t> stream;
  if ((data[0] & 1) == 0)
    stream = handshake();
  stream.insert(stream.end(), data + 1, data + size);

  rdr::MemInStream is(stream.data(), stream.size());
  rdr::MemOutStream os;
  Viewer viewer;
  viewer.setStreams(&is, &os);
  try {
    viewer.initialiseProtocol();
    while (viewer.processMsg()) {
      // Replies only grow; they aren't read
      if (os.length() > 1024 * 1024)
        os.clear();
    }
  } catch (std::exception&) {
  }
  return 0;
}
