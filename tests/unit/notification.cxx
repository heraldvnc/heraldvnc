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

#include <herald/Notification.h>

using namespace herald;

TEST(Notification, nobody)
{
  EXPECT_TRUE(notificationText({}).empty());
}

TEST(Notification, oneControlling)
{
  std::vector<TextRun> runs =
    notificationText({{1, "alice", "192.0.2.1", true}});
  EXPECT_EQ(plainText(runs),
            "This computer is being remotely controlled by: alice at "
            "192.0.2.1");
  for (const TextRun& r : runs)
    EXPECT_FALSE(r.alert);
}

TEST(Notification, unknownIsAlert)
{
  std::vector<TextRun> runs =
    notificationText({{1, "", "198.51.100.7", true}});
  EXPECT_EQ(plainText(runs),
            "This computer is being remotely controlled by: Unknown Remote "
            "User at 198.51.100.7");
  bool sawAlert = false;
  for (const TextRun& r : runs) {
    if (r.alert) {
      EXPECT_EQ(r.text, "Unknown Remote User");
      sawAlert = true;
    }
  }
  EXPECT_TRUE(sawAlert);
}

TEST(Notification, severalCommaSeparated)
{
  EXPECT_EQ(plainText(notificationText({{1, "alice", "192.0.2.1", true},
                                        {2, "bob", "192.0.2.2", true}})),
            "This computer is being remotely controlled by: alice at "
            "192.0.2.1, bob at 192.0.2.2");
}

TEST(Notification, viewOnly)
{
  EXPECT_EQ(plainText(notificationText({{1, "alice", "192.0.2.1", false}})),
            "This computer is being remotely viewed by: alice at 192.0.2.1");
}

TEST(Notification, mixed)
{
  EXPECT_EQ(plainText(notificationText({{1, "alice", "192.0.2.1", false},
                                        {2, "bob", "192.0.2.2", true}})),
            "This computer is being remotely controlled by: bob at "
            "192.0.2.2. Viewed by: alice at 192.0.2.1");
}

TEST(Notification, newSession)
{
  std::vector<Session> one = {{1, "alice", "192.0.2.1", true}};
  std::vector<Session> two = {{1, "alice", "192.0.2.1", true},
                              {2, "bob", "192.0.2.2", true}};
  std::vector<Session> changed = {{1, "alice", "192.0.2.1", false}};

  EXPECT_TRUE(hasNewSession({}, one));
  EXPECT_TRUE(hasNewSession(one, two));
  EXPECT_FALSE(hasNewSession(two, one));
  EXPECT_FALSE(hasNewSession(one, one));
  // Only the mode changed: no new toast
  EXPECT_FALSE(hasNewSession(one, changed));
}

TEST(Notification, aCrowdIsCountedNotListed)
{
  std::vector<Session> many;
  for (int i = 1; i <= 10; i++)
    many.push_back({(uint64_t)i, "", "198.51.100." + std::to_string(i), true});

  // All of them by default
  EXPECT_NE(plainText(notificationText(many)).find("198.51.100.10"),
            std::string::npos);

  // Three named, and the rest counted (in the alert color)
  std::vector<TextRun> runs = notificationText(many, 3);
  std::string text = plainText(runs);
  EXPECT_NE(text.find("198.51.100.3"), std::string::npos);
  EXPECT_EQ(text.find("198.51.100.4"), std::string::npos);
  EXPECT_NE(text.find(", and 7 more"), std::string::npos);
  EXPECT_TRUE(runs.back().alert);

  // Not more than the limit: no "more"
  many.resize(3);
  EXPECT_EQ(plainText(notificationText(many, 3)).find("more"),
            std::string::npos);
}
