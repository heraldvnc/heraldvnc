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

// The Hosts filter: what the config tool writes must be what the server
// reads back, and an entry that can't be read must be an error, never a
// guess.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>
#ifndef WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#endif

#include <memory>
#include <stdexcept>

#include <gtest/gtest.h>

#include <network/TcpSocket.h>

using network::TcpFilter;

static std::string roundTrip(const char* entry)
{
  return TcpFilter::patternToStr(TcpFilter::parsePattern(entry));
}

TEST(TcpFilter, writtenFormReadsBack)
{
  // The config tool saves patternToStr()'s output
  EXPECT_EQ(roundTrip("+192.168.1.0/24"), "+192.168.1.0/24");
  EXPECT_EQ(roundTrip("-10.1.2.3"), "-10.1.2.3/32");
  EXPECT_EQ(roundTrip("?fe80::1"), "?[fe80::1]/128");
  EXPECT_EQ(roundTrip("+[2001:db8::]/32"), "+[2001:db8::]/32");
  EXPECT_EQ(roundTrip("-"), "-");

  for (const char* e : {"+192.168.1.0/24", "?[fe80::1]/128",
                        "+[2001:db8::]/32", "-"}) {
    std::string once = roundTrip(e);
    EXPECT_EQ(roundTrip(once.c_str()), once) << e;
  }
}

TEST(TcpFilter, actions)
{
  EXPECT_EQ(TcpFilter::parsePattern("+1.2.3.4").action, TcpFilter::Accept);
  EXPECT_EQ(TcpFilter::parsePattern("-1.2.3.4").action, TcpFilter::Reject);
  EXPECT_EQ(TcpFilter::parsePattern("?1.2.3.4").action, TcpFilter::Query);
}

TEST(TcpFilter, spacesAroundEntries)
{
  EXPECT_EQ(roundTrip("  +10.0.0.1 "), "+10.0.0.1/32");
  EXPECT_EQ(roundTrip("\t-\r\n"), "-");
}

TEST(TcpFilter, entryWithoutActionIsAnError)
{
  // Used to drop the first character and leave the action unset
  EXPECT_THROW(TcpFilter::parsePattern("192.168.1.0/24"), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern("x10.1.2.3"), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern(""), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern("   "), std::exception);
}

TEST(TcpFilter, badBrackets)
{
  EXPECT_THROW(TcpFilter::parsePattern("+[fe80::1"), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern("+[]"), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern("+[10.0.0.1]"), std::exception);
}

TEST(TcpFilter, badPrefixLengths)
{
  EXPECT_THROW(TcpFilter::parsePattern("+10.0.0.0/33"), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern("+[fe80::]/129"), std::exception);
  // atoi() read these as 24, 0 (any address) and a huge number
  EXPECT_THROW(TcpFilter::parsePattern("+10.0.0.0/24x"), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern("+10.0.0.0/x"), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern("+10.0.0.0/-1"), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern("+10.0.0.0/"), std::exception);
  EXPECT_THROW(TcpFilter::parsePattern("+10.0.0.0/1/2"), std::exception);
  // A prefix needs an address to apply to
  EXPECT_THROW(TcpFilter::parsePattern("+/24"), std::exception);
}

TEST(TcpFilter, oneBadEntryFailsTheWholeFilter)
{
  EXPECT_THROW(TcpFilter("+10.0.0.1,192.168.0.0/16,-"), std::exception);
  EXPECT_THROW(TcpFilter("+[fe80::1/128,-"), std::exception);
  EXPECT_NO_THROW(TcpFilter("+[fe80::1]/128,-"));
  EXPECT_NO_THROW(TcpFilter("+10.0.0.1, -"));
}

// A real connection over loopback, checked against a filter
class FilterCheck : public ::testing::Test {
protected:
  void SetUp() override {
    struct sockaddr_in sin;

    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sin.sin_port = 0;
    listener.reset(new network::TcpListener((struct sockaddr*)&sin,
                                            sizeof(sin)));
  }

  bool allowed(const char* spec) {
    TcpFilter filter(spec);
    network::TcpSocket client("127.0.0.1", listener->getMyPort());
    std::unique_ptr<network::Socket> server(listener->accept());
    return filter.verifyConnection(server.get());
  }

  std::unique_ptr<network::TcpListener> listener;
};

TEST_F(FilterCheck, loopback)
{
  EXPECT_TRUE(allowed("+"));
  EXPECT_FALSE(allowed("-"));
  EXPECT_TRUE(allowed("+127.0.0.0/8,-"));
  EXPECT_FALSE(allowed("-127.0.0.1,+"));
  // The form the config tool writes for an IPv6 entry: the IPv4
  // loopback peer matches neither entry but the final "-"
  EXPECT_FALSE(allowed("+[fe80::1]/128,-"));
  // Nothing matches: refused
  EXPECT_FALSE(allowed("+10.0.0.1"));
}
