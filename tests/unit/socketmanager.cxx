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

// The Windows server's event loop: nothing that happens on a listening
// socket may throw out of SocketManager, or the server's message loop
// ends and the server exits.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <winsock2.h>

#include <list>
#include <memory>
#include <stdexcept>

#include <gtest/gtest.h>

#include <network/TcpSocket.h>
#include <rfb/PixelBuffer.h>
#include <rfb/SDesktop.h>
#include <rfb/VNCServerST.h>
#include <rfb_win32/SocketManager.h>

class Desktop : public rfb::SDesktop {
public:
  void init(rfb::VNCServer*) override {}
  void queryConnection(rfb::SConnection*) override {}
  void terminate() override {}
};

class Filter : public network::ConnectionFilter {
public:
  bool fail = false;
  bool verifyConnection(network::Socket*) override {
    if (fail)
      throw std::runtime_error("filter failed");
    return true;
  }
};

// Lets the test deliver a listener's event the way the message loop does
class Manager : public rfb::win32::SocketManager {
public:
  using SocketManager::processEvent;
  using SocketManager::checkTimeouts;
  HANDLE listenerEvent() { return listeners.begin()->first; }
  size_t connectionCount() { return connections.size(); }
};

class Loop : public ::testing::Test {
protected:
  void SetUp() override {
    struct sockaddr_in sin;

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sin.sin_port = 0;
    listener = new network::TcpListener((struct sockaddr*)&sin,
                                        sizeof(sin));
    listener->setFilter(&filter);
    port = listener->getMyPort();
    vnc.reset(new rfb::VNCServerST("test", &desktop));
    manager.reset(new Manager());
    manager->addListener(listener, vnc.get());
  }

  void TearDown() override {
    manager.reset();
    vnc.reset();
  }

  // A client connects; wait for the listener's event like getMessage()
  void connect() {
    clients.emplace_back(new network::TcpSocket("127.0.0.1", port));
    WaitForSingleObject(manager->listenerEvent(), 2000);
  }

  Desktop desktop;
  Filter filter;
  network::TcpListener* listener;  // owned by the manager
  int port;
  std::unique_ptr<rfb::VNCServerST> vnc;
  std::unique_ptr<Manager> manager;
  std::list<std::unique_ptr<network::TcpSocket>> clients;
};

TEST_F(Loop, acceptsAConnection)
{
  connect();
  manager->processEvent(manager->listenerEvent());
  EXPECT_EQ(manager->connectionCount(), 1u);
}

TEST_F(Loop, filterFailureDoesNotEscape)
{
  // Used to throw out of processEvent() and end the message loop
  filter.fail = true;
  connect();
  EXPECT_NO_THROW(manager->processEvent(manager->listenerEvent()));
  EXPECT_EQ(manager->connectionCount(), 0u);

  // The server carries on accepting
  filter.fail = false;
  connect();
  EXPECT_NO_THROW(manager->processEvent(manager->listenerEvent()));
  EXPECT_EQ(manager->connectionCount(), 1u);
}

TEST_F(Loop, brokenListenerDoesNotEscape)
{
  // accept() and WSAEnumNetworkEvents() both fail on a closed socket
  connect();
  listener->shutdown();
  EXPECT_NO_THROW(manager->processEvent(manager->listenerEvent()));
  EXPECT_NO_THROW(manager->checkTimeouts());
  EXPECT_EQ(manager->connectionCount(), 0u);
}
