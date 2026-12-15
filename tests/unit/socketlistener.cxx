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

// SocketListener::tryAccept(): whatever accept() runs into, a server's
// main loop gets null back instead of an exception, and running out of
// resources pauses the listener rather than letting the loop spin.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>
#ifdef WIN32
#include <winsock2.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <chrono>
#include <memory>
#include <stdexcept>
#include <thread>

#include <gtest/gtest.h>

#include <network/TcpSocket.h>

class Filter : public network::ConnectionFilter {
public:
  enum { Accept, Refuse, Throw } what = Accept;
  bool verifyConnection(network::Socket*) override {
    if (what == Throw)
      throw std::runtime_error("filter failed");
    return what == Accept;
  }
};

class Listener : public ::testing::Test {
protected:
  void SetUp() override {
    struct sockaddr_in sin;

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sin.sin_port = 0;
    listener.reset(new network::TcpListener((struct sockaddr*)&sin,
                                            sizeof(sin)));
    listener->setFilter(&filter);
  }

  void connect() {
    client.reset(new network::TcpSocket("127.0.0.1",
                                        listener->getMyPort()));
  }

  Filter filter;
  std::unique_ptr<network::TcpListener> listener;
  std::unique_ptr<network::TcpSocket> client;
};

TEST_F(Listener, accepts)
{
  bool refused = true;
  connect();
  std::unique_ptr<network::Socket> s(listener->tryAccept(&refused));
  EXPECT_NE(s, nullptr);
  EXPECT_FALSE(refused);
  EXPECT_EQ(listener->pauseRemaining(), 0);
}

TEST_F(Listener, refusalIsReported)
{
  bool refused = false;
  filter.what = Filter::Refuse;
  connect();
  EXPECT_EQ(listener->tryAccept(&refused), nullptr);
  EXPECT_TRUE(refused);
}

TEST_F(Listener, filterThatThrows)
{
  // accept() still throws, for callers that want to know, but frees the
  // new socket; tryAccept() turns it into "nothing accepted"
  bool refused = true;
  filter.what = Filter::Throw;
  connect();
  EXPECT_NO_THROW(EXPECT_EQ(listener->tryAccept(&refused), nullptr));
  EXPECT_FALSE(refused);
  EXPECT_EQ(listener->pauseRemaining(), 0);

  connect();
  EXPECT_THROW(listener->accept(), std::exception);
}

TEST_F(Listener, failedAcceptDoesNotThrow)
{
  // What used to end the server: ::accept() itself failing
  listener->shutdown();
  for (int i = 0; i < 5; i++)
    EXPECT_NO_THROW(EXPECT_EQ(listener->tryAccept(), nullptr));
  // Not for lack of resources, so no pause
  EXPECT_EQ(listener->pauseRemaining(), 0);
}

#ifndef WIN32
TEST_F(Listener, outOfFilesPauses)
{
  struct rlimit old, low;
  int next;

  connect();

  // Allow exactly the files already open, so accept() gets EMFILE
  ASSERT_EQ(getrlimit(RLIMIT_NOFILE, &old), 0);
  next = dup(0);
  ASSERT_GE(next, 0);
  close(next);
  low = old;
  low.rlim_cur = next;
  ASSERT_EQ(setrlimit(RLIMIT_NOFILE, &low), 0);

  network::Socket* s = listener->tryAccept();
  int pause = listener->pauseRemaining();
  // Paused: doesn't even try, so a loop calling it can't spin
  network::Socket* again = listener->tryAccept();

  ASSERT_EQ(setrlimit(RLIMIT_NOFILE, &old), 0);

  EXPECT_EQ(s, nullptr);
  EXPECT_GT(pause, 0);
  EXPECT_LE(pause, 100);
  EXPECT_EQ(again, nullptr);

  // The connection waited; once the pause is over it gets in
  std::this_thread::sleep_for(std::chrono::milliseconds(pause + 10));
  EXPECT_EQ(listener->pauseRemaining(), 0);
  std::unique_ptr<network::Socket> late(listener->tryAccept());
  EXPECT_NE(late, nullptr);
}
#endif
