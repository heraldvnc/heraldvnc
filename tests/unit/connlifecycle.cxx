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

// A connection's life as the desktop sees it: the desktop hears about
// every connection it was asked about when it ends, connections have ids
// that are never reused, and losing control lets go of held input.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>
#ifdef WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#endif

#include <list>
#include <memory>
#include <set>
#include <vector>

#include <gtest/gtest.h>

#include <core/Configuration.h>
#include <core/Timer.h>
#include <network/TcpSocket.h>
#include <rfb/PixelBuffer.h>
#include <rfb/SConnection.h>
#include <rfb/SDesktop.h>
#include <rfb/VNCServerST.h>

static const uint32_t XK_Control_L = 0xffe3;

class Desktop : public rfb::SDesktop {
public:
  Desktop() : pb(rfb::PixelFormat(32, 24, false, true, 255, 255, 255,
                                  16, 8, 0), 64, 48) {}

  void init(rfb::VNCServer* vs) override { server = vs; }
  void start() override { server->setPixelBuffer(&pb); }
  void stop() override { server->setPixelBuffer(nullptr); }
  bool decidesAccess() const override { return true; }
  void queryConnection(rfb::SConnection* conn) override {
    queried.insert(conn->getId());
    server->approveConnection(conn, accept, accept ? nullptr : "No");
  }
  void connectionClosed(rfb::SConnection* conn) override {
    closed.push_back(conn->getId());
  }
  void terminate() override {}
  void keyEvent(uint32_t keysym, uint32_t, bool down) override {
    keys.push_back({keysym, down});
  }
  void pointerEvent(const core::Point&, uint16_t buttonMask) override {
    buttons.push_back(buttonMask);
  }

  rfb::ManagedPixelBuffer pb;
  rfb::VNCServer* server = nullptr;
  bool accept = true;
  std::set<uint64_t> queried;
  std::vector<uint64_t> closed;
  std::vector<std::pair<uint32_t, bool>> keys;
  std::vector<uint16_t> buttons;
};

// One viewer: the client end is driven by hand, the server end belongs
// to the VNCServerST under test
struct Viewer {
  std::unique_ptr<network::TcpSocket> client;
  std::unique_ptr<network::Socket> server;
};

class Lifecycle : public ::testing::Test {
protected:
  void SetUp() override {
    struct sockaddr_in sin;

    core::Configuration::setParam("SecurityTypes", "None");

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sin.sin_port = 0;
    listener.reset(new network::TcpListener((struct sockaddr*)&sin,
                                            sizeof(sin)));
    vnc.reset(new rfb::VNCServerST("test", &desktop));
  }

  void TearDown() override {
    for (Viewer& v : viewers) {
      if (v.server && vnc->getConnection(v.server.get()))
        vnc->removeSocket(v.server.get());
    }
    vnc.reset();
  }

  Viewer& open() {
    viewers.emplace_back();
    Viewer& v = viewers.back();
    v.client.reset(new network::TcpSocket("127.0.0.1",
                                          listener->getMyPort()));
    v.server.reset(listener->accept());
    vnc->addSocket(v.server.get());
    return v;
  }

  void send(Viewer& v, const void* data, size_t len) {
    ASSERT_EQ(::send(v.client->getFd(), (const char*)data, (int)len, 0),
              (int)len);
  }

  // Version, None, ClientInit (shared)
  void handshake(Viewer& v) {
    const char hs[] = "RFB 003.008\n\x01\x01";
    send(v, hs, sizeof(hs) - 1);
    pump(v);
  }

  void key(Viewer& v, uint32_t keysym, bool down) {
    uint8_t msg[8] = {4, (uint8_t)down, 0, 0,
                      (uint8_t)(keysym >> 24), (uint8_t)(keysym >> 16),
                      (uint8_t)(keysym >> 8), (uint8_t)keysym};
    send(v, msg, sizeof(msg));
  }

  void pointer(Viewer& v, uint8_t mask) {
    uint8_t msg[6] = {5, mask, 0, 10, 0, 10};
    send(v, msg, sizeof(msg));
  }

  // Let the server read and answer, and throw away what it sends
  void pump(Viewer& v) {
    for (int i = 0; i < 20; i++) {
      vnc->processSocketReadEvent(v.server.get());
      vnc->processSocketWriteEvent(v.server.get());
      core::Timer::checkTimeouts();
      drain(v);
    }
  }

  void drain(Viewer& v) {
    char buf[4096];
    if (!v.client)
      return;
    for (;;) {
      fd_set fds;
      struct timeval tv = {0, 1000};
      FD_ZERO(&fds);
      FD_SET(v.client->getFd(), &fds);
      if (select(v.client->getFd() + 1, &fds, nullptr, nullptr, &tv) <= 0)
        return;
      if (recv(v.client->getFd(), buf, sizeof(buf), 0) <= 0)
        return;
    }
  }

  // The viewer goes away; the server notices and is told to remove it
  void leave(Viewer& v) {
    v.client.reset();
    for (int i = 0; i < 50 && !v.server->isShutdownRead(); i++)
      pump(v);
    vnc->removeSocket(v.server.get());
  }

  rfb::SConnection* conn(Viewer& v) {
    return vnc->getConnection(v.server.get());
  }

  Desktop desktop;
  std::unique_ptr<network::TcpListener> listener;
  std::unique_ptr<rfb::VNCServerST> vnc;
  std::list<Viewer> viewers;
};

TEST_F(Lifecycle, closedAfterLeaving)
{
  // close() moves the connection out of the authenticated states before
  // it's removed, which used to skip connectionClosed()
  Viewer& v = open();
  handshake(v);
  ASSERT_TRUE(conn(v)->authenticated());
  uint64_t id = conn(v)->getId();
  EXPECT_EQ(desktop.queried.count(id), 1u);

  leave(v);
  ASSERT_EQ(desktop.closed.size(), 1u);
  EXPECT_EQ(desktop.closed[0], id);
}

TEST_F(Lifecycle, closedAfterRejection)
{
  desktop.accept = false;
  Viewer& v = open();
  handshake(v);
  uint64_t id = *desktop.queried.begin();

  leave(v);
  ASSERT_EQ(desktop.closed.size(), 1u);
  EXPECT_EQ(desktop.closed[0], id);
}

TEST_F(Lifecycle, notClosedIfNeverAsked)
{
  // Left before authenticating: the desktop never knew of it
  Viewer& v = open();
  const char version[] = "RFB 003.008\n";
  send(v, version, sizeof(version) - 1);
  pump(v);
  leave(v);
  EXPECT_TRUE(desktop.queried.empty());
  EXPECT_TRUE(desktop.closed.empty());
}

TEST_F(Lifecycle, idsAreNeverReused)
{
  std::set<uint64_t> seen;

  for (int i = 0; i < 5; i++) {
    Viewer& v = open();
    handshake(v);
    uint64_t id = conn(v)->getId();
    EXPECT_NE(id, 0u);
    EXPECT_TRUE(seen.insert(id).second) << "id " << id << " reused";
    EXPECT_EQ(vnc->getConnectionById(id), conn(v));
    leave(v);
    EXPECT_EQ(vnc->getConnectionById(id), nullptr);
  }
  EXPECT_EQ(desktop.closed.size(), 5u);
}

TEST_F(Lifecycle, idsAreNotAddresses)
{
  // Ids go to other processes, which must not learn addresses
  Viewer& v = open();
  handshake(v);
  EXPECT_NE(conn(v)->getId(), (uint64_t)(uintptr_t)conn(v));
  EXPECT_NE(conn(v)->getId(), (uint64_t)(uintptr_t)v.server.get());
}

TEST_F(Lifecycle, losingControlReleasesKeysAndButtons)
{
  // The key-up and button-up that follow are dropped, so the server
  // must let go itself
  Viewer& v = open();
  handshake(v);
  key(v, XK_Control_L, true);
  pointer(v, 1);
  pump(v);
  ASSERT_EQ(desktop.keys.size(), 1u);
  ASSERT_FALSE(desktop.buttons.empty());
  EXPECT_EQ(desktop.buttons.back(), 1);

  conn(v)->setAccessRights(rfb::AccessView);
  ASSERT_EQ(desktop.keys.size(), 2u);
  EXPECT_EQ(desktop.keys[1].first, XK_Control_L);
  EXPECT_FALSE(desktop.keys[1].second);
  EXPECT_EQ(desktop.buttons.back(), 0);

  // What the viewer sends now changes nothing
  size_t buttons = desktop.buttons.size();
  key(v, XK_Control_L, false);
  pointer(v, 0);
  pump(v);
  EXPECT_EQ(desktop.keys.size(), 2u);
  EXPECT_EQ(desktop.buttons.size(), buttons);
}

TEST_F(Lifecycle, keepingControlReleasesNothing)
{
  Viewer& v = open();
  handshake(v);
  key(v, XK_Control_L, true);
  pointer(v, 1);
  pump(v);
  size_t buttons = desktop.buttons.size();

  conn(v)->setAccessRights(rfb::AccessDefault);
  EXPECT_EQ(desktop.keys.size(), 1u);
  EXPECT_EQ(desktop.buttons.size(), buttons);
}
