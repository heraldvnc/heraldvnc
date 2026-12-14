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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <gtest/gtest.h>

#include <rfb/LoginLimits.h>

using namespace rfb::login;

TEST(LoginLimits, groupOfIPv4)
{
  EXPECT_EQ(groupOf("192.0.2.7"), "192.0.2.7");
}

TEST(LoginLimits, groupOfIPv6IsTheSlash64)
{
  EXPECT_EQ(groupOf("[2001:db8:1:2:3:4:5:6]"), "2001:db8:1:2::/64");
  EXPECT_EQ(groupOf("[2001:db8:1:2:ffff::1]"), "2001:db8:1:2::/64");
  EXPECT_EQ(groupOf("2001:db8:1:2::9"), "2001:db8:1:2::/64");
  EXPECT_NE(groupOf("[2001:db8:1:3::1]"), groupOf("[2001:db8:1:2::1]"));
  EXPECT_EQ(groupOf("[::1]"), "0:0:0:0::/64");
}

TEST(LoginLimits, groupOfMappedIPv4)
{
  EXPECT_EQ(groupOf("[::ffff:192.0.2.7]"), "192.0.2.7");
}

TEST(LoginLimits, groupOfOther)
{
  // Whatever else a socket says (a Unix socket's peer) stays as it is
  EXPECT_EQ(groupOf(""), "");
  EXPECT_EQ(groupOf("[not an address]"), "not an address");
}

static std::vector<Waiting> from(const char* group, size_t n,
                                 bool gateway = false)
{
  return std::vector<Waiting>(n, Waiting{group, gateway});
}

TEST(LoginLimits, acceptsBelowTheLimits)
{
  size_t drop;
  EXPECT_EQ(decide({}, "a", false, 16, 4, &drop), Verdict::Accept);
  EXPECT_EQ(decide(from("a", 3), "a", false, 16, 4, &drop),
            Verdict::Accept);
  EXPECT_EQ(drop, 0u);
}

TEST(LoginLimits, refusesTheFifthFromOneAddress)
{
  size_t drop;
  EXPECT_EQ(decide(from("a", 4), "a", false, 16, 4, &drop),
            Verdict::RefuseAddress);
  // Others are still welcome
  EXPECT_EQ(decide(from("a", 4), "b", false, 16, 4, &drop),
            Verdict::Accept);
}

TEST(LoginLimits, gatewaysHaveNoPerAddressLimit)
{
  size_t drop;
  EXPECT_EQ(decide(from("g", 10, true), "g", true, 16, 4, &drop),
            Verdict::Accept);
  // And their connections don't count against an ordinary client from
  // the same address
  EXPECT_EQ(decide(from("g", 10, true), "g", false, 16, 4, &drop),
            Verdict::Accept);
}

TEST(LoginLimits, fullDropsTheOldest)
{
  std::vector<Waiting> w;
  size_t drop;

  for (int i = 0; i < 16; i++)
    w.push_back({"10.0.0." + std::to_string(i), false});
  EXPECT_EQ(decide(w, "192.0.2.1", false, 16, 4, &drop),
            Verdict::DropOldest);
  EXPECT_EQ(drop, 1u);
  // Gateways too: the global limit is for everyone
  EXPECT_EQ(decide(from("g", 16, true), "g", true, 16, 4, &drop),
            Verdict::DropOldest);
  EXPECT_EQ(drop, 1u);
}

TEST(LoginLimits, perAddressBeforeMakingRoom)
{
  // A full server and an address at its limit: refused, nobody dropped
  std::vector<Waiting> w = from("a", 4);
  std::vector<Waiting> rest = from("b", 12, true);
  size_t drop;

  w.insert(w.end(), rest.begin(), rest.end());
  EXPECT_EQ(decide(w, "a", false, 16, 4, &drop), Verdict::RefuseAddress);
  EXPECT_EQ(drop, 0u);
}

TEST(LoginLimits, aLowerLimitDropsSeveral)
{
  // The setting was lowered while more were waiting
  size_t drop;
  std::vector<Waiting> w;
  for (int i = 0; i < 10; i++)
    w.push_back({std::to_string(i), false});
  EXPECT_EQ(decide(w, "x", false, 8, 4, &drop), Verdict::DropOldest);
  EXPECT_EQ(drop, 3u);
}
