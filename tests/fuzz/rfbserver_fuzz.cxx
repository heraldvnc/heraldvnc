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

// The RFB server as a remote client sees it: the version and security
// handshakes, every security type the server offers, ClientInit and the
// client messages, through the real VNCServerST and VNCSConnectionST.
//
// The first input byte picks the security types; the rest is what the
// client sends. Replies are read and thrown away.

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <core/Configuration.h>
#include <core/LogWriter.h>
#include <core/Logger_stdio.h>
#include <core/Timer.h>

#include <network/Socket.h>

#include <rfb/PixelBuffer.h>
#include <rfb/SConnection.h>
#include <rfb/SDesktop.h>
#include <rfb/VNCServerST.h>

namespace {

  class PairSocket : public network::Socket {
  public:
    PairSocket(int fd) : network::Socket(fd) {}
    const char* getPeerAddress() override { return "fuzz"; }
    const char* getPeerEndpoint() override { return "fuzz::1"; }
  };

  class Desktop : public rfb::SDesktop {
  public:
    Desktop()
      : pb(rfb::PixelFormat(32, 24, false, true, 255, 255, 255, 16, 8, 0),
           64, 48),
        server(nullptr) {}
    void init(rfb::VNCServer* vs) override { server = vs; }
    void start() override { server->setPixelBuffer(&pb); }
    void stop() override { server->setPixelBuffer(nullptr); }
    void queryConnection(rfb::SConnection* conn) override {
      server->approveConnection(conn, true, nullptr);
    }
    void terminate() override {}
    unsigned int setScreenLayout(int, int,
                                 const rfb::ScreenSet&) override {
      return 0;
    }
  private:
    rfb::ManagedPixelBuffer pb;
    rfb::VNCServer* server;
  };

  // libFuzzer's working directory may not be ours
  std::string keyPath;

  const char* securityTypes[] = {
    "None",
    "VncAuth",
    "TLSNone,TLSVnc",
    "RA2,RA2ne,RA2_256,RA2ne_256",
    "VeNCrypt,TLSNone,VncAuth,None",
  };
  const size_t numSecurityTypes =
    sizeof(securityTypes) / sizeof(securityTypes[0]);

  void drain(int fd) {
    char buf[65536];
    while (read(fd, buf, sizeof(buf)) > 0)
      ;
  }

}

extern "C" int LLVMFuzzerInitialize(int* /*argc*/, char*** /*argv*/)
{
  const char* key = getenv("FUZZ_RSA_KEY");
  keyPath = key ? key : "rsakey.pem";
  core::Configuration::setParam("RSAKey", keyPath.c_str());
  // "password" as the VNC password (obfuscated, hex)
  core::Configuration::setParam("Password", "dbd83cfd727a1458");
  core::Configuration::setParam("UseBlacklist", "0");
  core::Configuration::setParam("FrameRate", "1000");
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

  core::Configuration::setParam("SecurityTypes",
                                securityTypes[data[0] % numSecurityTypes]);
  data++;
  size--;

  int fds[2];
  if (socketpair(AF_UNIX, SOCK_STREAM, 0, fds) != 0)
    abort();
  fcntl(fds[1], F_SETFL, O_NONBLOCK);

  Desktop desktop;
  PairSocket* sock = new PairSocket(fds[0]);
  {
    rfb::VNCServerST server("fuzz", &desktop);
    server.addSocket(sock);

    size_t sent = 0;
    bool closed = false;
    // Enough rounds for the input to be read; a stuck connection ends here
    for (int round = 0; round < 64 && !sock->isShutdownRead(); round++) {
      if (sent < size) {
        ssize_t n = write(fds[1], data + sent, size - sent);
        if (n > 0)
          sent += n;
      } else if (!closed) {
        shutdown(fds[1], SHUT_WR);
        closed = true;
      }
      try {
        server.processSocketReadEvent(sock);
        server.processSocketWriteEvent(sock);
      } catch (std::exception&) {
        break;
      }
      core::Timer::checkTimeouts();
      drain(fds[1]);
    }

    server.removeSocket(sock);
  }
  delete sock;
  close(fds[1]);
  return 0;
}
