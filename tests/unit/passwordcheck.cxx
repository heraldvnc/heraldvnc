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

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include <gtest/gtest.h>

#include <core/Configuration.h>

#include <rfb/PasswordCheck.h>
#include <rfb/SSecurityPlain.h>

static std::atomic<int> checksRun(0);

// Takes its time, like PAM after a wrong password
class SlowValidator : public rfb::PasswordValidator {
protected:
  bool validateInternal(rfb::SConnection*, const char* username,
                        const char* password, std::string&) override {
    checksRun++;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    return std::string(username) == "alice" &&
           std::string(password) == "secret";
  }
};

static bool waitDone(const rfb::PasswordCheck& c)
{
  for (int i = 0; i < 300 && !c.done(); i++)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  return c.done();
}

class PasswordCheckTest : public ::testing::Test {
protected:
  void SetUp() override {
    rfb::PasswordValidator::plainUsers.setParam("alice,bob");
  }
};

TEST_F(PasswordCheckTest, doesntWaitForTheAnswer)
{
  auto t0 = std::chrono::steady_clock::now();
  rfb::PasswordCheck c(new SlowValidator(), "alice", "secret");
  auto took = std::chrono::steady_clock::now() - t0;

  EXPECT_LT(took, std::chrono::milliseconds(100));
  EXPECT_FALSE(c.done());
  ASSERT_TRUE(waitDone(c));
  EXPECT_TRUE(c.succeeded());
}

TEST_F(PasswordCheckTest, wrongPasswordFails)
{
  rfb::PasswordCheck c(new SlowValidator(), "alice", "nope");
  ASSERT_TRUE(waitDone(c));
  EXPECT_FALSE(c.succeeded());
}

TEST_F(PasswordCheckTest, userNotInPlainUsersFailsAtOnce)
{
  int before = checksRun;
  rfb::PasswordCheck c(new SlowValidator(), "mallory", "secret");
  EXPECT_TRUE(c.done());
  EXPECT_FALSE(c.succeeded());
  // Its password wasn't even tried
  EXPECT_EQ(checksRun, before);
}

TEST_F(PasswordCheckTest, goneBeforeTheAnswer)
{
  // The connection went away during the check: nothing breaks, and the
  // check still finishes on its own
  int before = checksRun;
  {
    rfb::PasswordCheck c(new SlowValidator(), "bob", "x");
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  EXPECT_EQ(checksRun, before + 1);
}

TEST_F(PasswordCheckTest, severalAtOnce)
{
  // Each on its own thread: four take about as long as one
  auto t0 = std::chrono::steady_clock::now();
  rfb::PasswordCheck a(new SlowValidator(), "alice", "secret");
  rfb::PasswordCheck b(new SlowValidator(), "bob", "x");
  rfb::PasswordCheck c(new SlowValidator(), "alice", "y");
  rfb::PasswordCheck d(new SlowValidator(), "alice", "secret");
  ASSERT_TRUE(waitDone(a) && waitDone(b) && waitDone(c) && waitDone(d));
  EXPECT_LT(std::chrono::steady_clock::now() - t0,
            std::chrono::milliseconds(900));
  EXPECT_TRUE(a.succeeded());
  EXPECT_FALSE(b.succeeded());
  EXPECT_FALSE(c.succeeded());
  EXPECT_TRUE(d.succeeded());
}
