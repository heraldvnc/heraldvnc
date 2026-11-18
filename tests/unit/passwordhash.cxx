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

#include <chrono>
#include <stdint.h>
#include <string.h>
#include <string>

#include <nettle/pbkdf2.h>

#include <gtest/gtest.h>

#include <core/Configuration.h>

#include <rfb/HeraldPasswordValidator.h>
#include <rfb/PasswordCheck.h>
#include <rfb/PasswordHash.h>
#include <rfb/SSecurityPlain.h>

#include <atomic>
#include <memory>
#include <thread>

// Few rounds, so that the tests are quick; one test uses the real count
static const unsigned Quick = 1000;

class PasswordHashTest : public ::testing::Test {
protected:
  void SetUp() override {
    rfb::passwordHash.setParam("");
    rfb::readOnlyPasswordHash.setParam("");
  }
};

TEST_F(PasswordHashTest, matchesTheRightPassword)
{
  std::string h = rfb::makePasswordHash("correct horse battery", Quick);
  EXPECT_TRUE(rfb::checkPasswordHash(h.c_str(), "correct horse battery"));
}

TEST_F(PasswordHashTest, refusesOthers)
{
  std::string h = rfb::makePasswordHash("correct horse battery", Quick);
  EXPECT_FALSE(rfb::checkPasswordHash(h.c_str(), "correct horse batter"));
  EXPECT_FALSE(rfb::checkPasswordHash(h.c_str(), "correct horse battery "));
  EXPECT_FALSE(rfb::checkPasswordHash(h.c_str(), "Correct horse battery"));
  EXPECT_FALSE(rfb::checkPasswordHash(h.c_str(), ""));
}

TEST_F(PasswordHashTest, longPasswordsCountToTheEnd)
{
  // The classic password stops at 8 characters; this one doesn't
  std::string h = rfb::makePasswordHash("12345678-and-more", Quick);
  EXPECT_FALSE(rfb::checkPasswordHash(h.c_str(), "12345678"));
  EXPECT_TRUE(rfb::checkPasswordHash(h.c_str(), "12345678-and-more"));
  EXPECT_FALSE(rfb::checkPasswordHash(h.c_str(), "12345678-and-mord"));
}

TEST_F(PasswordHashTest, upTo255Characters)
{
  std::string p(rfb::MaxHeraldPasswordLength, 'x');
  std::string h = rfb::makePasswordHash(p.c_str(), Quick);
  EXPECT_TRUE(rfb::checkPasswordHash(h.c_str(), p.c_str()));
  std::string q = p;
  q.back() = 'y';
  EXPECT_FALSE(rfb::checkPasswordHash(h.c_str(), q.c_str()));
  EXPECT_THROW(rfb::makePasswordHash((p + "x").c_str(), Quick),
               std::invalid_argument);
  EXPECT_FALSE(rfb::checkPasswordHash(h.c_str(), (p + "x").c_str()));
}

TEST_F(PasswordHashTest, refusesAnEmptyPassword)
{
  EXPECT_THROW(rfb::makePasswordHash("", Quick), std::invalid_argument);
  std::string h = rfb::makePasswordHash("x", Quick);
  EXPECT_FALSE(rfb::checkPasswordHash(h.c_str(), ""));
}

TEST_F(PasswordHashTest, eachHashHasItsOwnSalt)
{
  std::string a = rfb::makePasswordHash("same password", Quick);
  std::string b = rfb::makePasswordHash("same password", Quick);
  EXPECT_NE(a, b);
  EXPECT_TRUE(rfb::checkPasswordHash(a.c_str(), "same password"));
  EXPECT_TRUE(rfb::checkPasswordHash(b.c_str(), "same password"));
}

TEST_F(PasswordHashTest, hasTheDocumentedShape)
{
  std::string h = rfb::makePasswordHash("pw", Quick);
  EXPECT_EQ(h.rfind("pbkdf2-sha256$1000$", 0), 0u);
  EXPECT_EQ(h.size(), strlen("pbkdf2-sha256$1000$") + 32 + 1 + 64);
  EXPECT_TRUE(rfb::isPasswordHash(h.c_str()));
  // The password isn't in it
  EXPECT_EQ(h.find("pw"), std::string::npos);
}

TEST_F(PasswordHashTest, neverMatchesAMalformedHash)
{
  const char* bad[] = {
    "", "pw", "secret", "pbkdf2-sha256", "pbkdf2-sha256$$$",
    "pbkdf2-sha256$0$00112233445566778899aabbccddeeff$"
      "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff",
    "pbkdf2-sha256$1000$0011$00",
    "pbkdf2-sha256$1000$00112233445566778899aabbccddeeff$"
      "00112233445566778899aabbccddeeff00112233445566778899aabbccddeefg",
    "pbkdf2-sha256$99999999999$00112233445566778899aabbccddeeff$"
      "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff",
    "md5$1000$00112233445566778899aabbccddeeff$"
      "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff",
  };
  for (const char* b : bad) {
    EXPECT_FALSE(rfb::isPasswordHash(b)) << b;
    EXPECT_FALSE(rfb::checkPasswordHash(b, "pw")) << b;
    EXPECT_FALSE(rfb::checkPasswordHash(b, "")) << b;
  }
}

TEST_F(PasswordHashTest, theNettlePrimitiveIsPBKDF2HmacSha256)
{
  // The published vector: password "password", salt "salt", 1 round
  uint8_t out[32];
  pbkdf2_hmac_sha256(8, (const uint8_t*)"password", 1, 4,
                     (const uint8_t*)"salt", sizeof(out), out);
  static const uint8_t want[32] = {
    0x12,0x0f,0xb6,0xcf,0xfc,0xf8,0xb3,0x2c,0x43,0xe7,0x22,0x52,0x56,0xc4,
    0xf8,0x37,0xa8,0x65,0x48,0xc9,0x2c,0xcc,0x35,0x48,0x08,0x05,0x98,0x7c,
    0xb7,0x0b,0xe1,0x7b };
  EXPECT_EQ(memcmp(out, want, sizeof(out)), 0);
}

TEST_F(PasswordHashTest, matchesTheFullAndTheReadOnlyPassword)
{
  rfb::passwordHash.setParam(rfb::makePasswordHash("full access", Quick).c_str());
  rfb::readOnlyPasswordHash.setParam(
    rfb::makePasswordHash("just watching", Quick).c_str());
  EXPECT_TRUE(rfb::heraldPasswordConfigured());
  EXPECT_EQ(rfb::matchHeraldPassword("full access"), 1);
  EXPECT_EQ(rfb::matchHeraldPassword("just watching"), 2);
  EXPECT_EQ(rfb::matchHeraldPassword("neither"), 0);
  EXPECT_EQ(rfb::matchHeraldPassword(""), 0);
}

TEST_F(PasswordHashTest, nothingConfiguredMeansNoMatch)
{
  EXPECT_FALSE(rfb::heraldPasswordConfigured());
  EXPECT_EQ(rfb::matchHeraldPassword("anything"), 0);
}

TEST_F(PasswordHashTest, theLoginNameIsNotCaseSensitive)
{
  EXPECT_TRUE(rfb::isHeraldLoginName("heraldvnc"));
  EXPECT_TRUE(rfb::isHeraldLoginName("HeraldVNC"));
  EXPECT_FALSE(rfb::isHeraldLoginName("heraldvnc2"));
  EXPECT_FALSE(rfb::isHeraldLoginName(""));
}

TEST_F(PasswordHashTest, theRealWorkFactorIsSlowButBearable)
{
  auto t0 = std::chrono::steady_clock::now();
  std::string h = rfb::makePasswordHash("timing");
  auto took = std::chrono::steady_clock::now() - t0;
  EXPECT_TRUE(rfb::checkPasswordHash(h.c_str(), "timing"));
  // Slow enough to hold back guessing, quick enough to log in
  EXPECT_GT(took, std::chrono::milliseconds(20));
  EXPECT_LT(took, std::chrono::milliseconds(5000));
}

static bool waitDone(const rfb::PasswordCheck& c)
{
  for (int i = 0; i < 500 && !c.done(); i++)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  return c.done();
}

// A stand-in for the system's account check
class AccountValidator : public rfb::PasswordValidator {
protected:
  bool validateInternal(rfb::SConnection*, const char* username,
                        const char* password, std::string&) override {
    return std::string(username) == "alice" &&
           std::string(password) == "alice's password";
  }
};

TEST_F(PasswordHashTest, theRSAAESStepTakesAnyNameAndTellsWhichPassword)
{
  rfb::passwordHash.setParam(rfb::makePasswordHash("full access", Quick).c_str());
  rfb::readOnlyPasswordHash.setParam(
    rfb::makePasswordHash("just watching", Quick).c_str());

  struct { const char* user; const char* pw; bool ok; int which; } cases[] = {
    { "", "full access", true, 1 },
    { "whoever", "full access", true, 1 },
    { "", "just watching", true, 2 },
    { "", "wrong", false, 0 },
    { "", "full acces", false, 0 },
  };
  for (auto& c : cases) {
    auto match = std::make_shared<std::atomic<int>>(0);
    rfb::PasswordCheck check(rfb::HeraldPasswordValidator::forPassword(match),
                             c.user, c.pw, false);
    ASSERT_TRUE(waitDone(check));
    EXPECT_EQ(check.succeeded(), c.ok) << c.user << " / " << c.pw;
    EXPECT_EQ(match->load(), c.which) << c.user << " / " << c.pw;
  }
}

TEST_F(PasswordHashTest, theRSAAESStepWithoutTheCheckedUserListIgnoresPlainUsers)
{
  // PlainUsers lists nobody here, yet the HeraldVNC password still counts
  rfb::PasswordValidator::plainUsers.setParam("");
  rfb::passwordHash.setParam(rfb::makePasswordHash("pw one", Quick).c_str());
  auto match = std::make_shared<std::atomic<int>>(0);
  rfb::PasswordCheck check(rfb::HeraldPasswordValidator::forPassword(match),
                           "x", "pw one", false);
  ASSERT_TRUE(waitDone(check));
  EXPECT_TRUE(check.succeeded());
}

TEST_F(PasswordHashTest, theTLSPlainLoginTakesTheHeraldNameAndLeavesAccountsAlone)
{
  rfb::PasswordValidator::plainUsers.setParam("alice");
  rfb::passwordHash.setParam(rfb::makePasswordHash("a long shared pass", Quick).c_str());

  struct { const char* user; const char* pw; bool ok; } cases[] = {
    { "heraldvnc", "a long shared pass", true },
    { "HeraldVNC", "a long shared pass", true },
    { "heraldvnc", "wrong", false },
    { "heraldvnc", "alice's password", false },
    { "alice", "alice's password", true },
    // An account's name doesn't take the HeraldVNC password
    { "alice", "a long shared pass", false },
    { "mallory", "a long shared pass", false },
  };
  for (auto& c : cases) {
    rfb::PasswordCheck check(
      rfb::HeraldPasswordValidator::forLogin(new AccountValidator()),
      c.user, c.pw);
    ASSERT_TRUE(waitDone(check));
    EXPECT_EQ(check.succeeded(), c.ok) << c.user << " / " << c.pw;
  }
}

TEST_F(PasswordHashTest, theHeraldNameDoesNothingUntilAPasswordIsSet)
{
  rfb::PasswordValidator::plainUsers.setParam("alice");
  rfb::PasswordCheck check(
    rfb::HeraldPasswordValidator::forLogin(new AccountValidator()),
    "heraldvnc", "anything");
  ASSERT_TRUE(waitDone(check));
  EXPECT_FALSE(check.succeeded());
}

TEST_F(PasswordHashTest, theReadOnlyPasswordIsNoLoginForTLSPlain)
{
  rfb::PasswordValidator::plainUsers.setParam("alice");
  rfb::passwordHash.setParam(rfb::makePasswordHash("full", Quick).c_str());
  rfb::readOnlyPasswordHash.setParam(rfb::makePasswordHash("watch", Quick).c_str());
  rfb::PasswordCheck check(
    rfb::HeraldPasswordValidator::forLogin(nullptr), "heraldvnc", "watch");
  ASSERT_TRUE(waitDone(check));
  EXPECT_FALSE(check.succeeded());
}

TEST_F(PasswordHashTest, aCheckDoesntHoldUpTheCaller)
{
  rfb::passwordHash.setParam(rfb::makePasswordHash("slow one").c_str());
  auto t0 = std::chrono::steady_clock::now();
  auto match = std::make_shared<std::atomic<int>>(0);
  rfb::PasswordCheck check(rfb::HeraldPasswordValidator::forPassword(match),
                           "", "slow one", false);
  auto took = std::chrono::steady_clock::now() - t0;
  // The 600000 rounds run on the thread, not here
  EXPECT_LT(took, std::chrono::milliseconds(50));
  ASSERT_TRUE(waitDone(check));
  EXPECT_TRUE(check.succeeded());
}

TEST_F(PasswordHashTest, aSettingThatIsNotAHashIsConfiguredButNeverMatches)
{
  rfb::passwordHash.setParam("herald1");
  EXPECT_TRUE(rfb::heraldPasswordConfigured());
  EXPECT_FALSE(rfb::heraldPasswordUsable());
  EXPECT_EQ(rfb::matchHeraldPassword("herald1"), 0);
  EXPECT_EQ(rfb::matchHeraldPassword(""), 0);

  auto match = std::make_shared<std::atomic<int>>(0);
  rfb::PasswordCheck check(rfb::HeraldPasswordValidator::forPassword(match),
                           "", "herald1", false);
  ASSERT_TRUE(waitDone(check));
  EXPECT_FALSE(check.succeeded());
}

TEST_F(PasswordHashTest, aCheckUsesTheSettingsAsTheyWereWhenItWasMade)
{
  rfb::passwordHash.setParam(rfb::makePasswordHash("first one", Quick).c_str());
  auto match = std::make_shared<std::atomic<int>>(0);
  rfb::HeraldPasswordValidator* v =
    rfb::HeraldPasswordValidator::forPassword(match);
  // Reloaded settings, before the thread runs
  rfb::passwordHash.setParam(rfb::makePasswordHash("second one", Quick).c_str());
  rfb::PasswordCheck check(v, "", "first one", false);
  ASSERT_TRUE(waitDone(check));
  EXPECT_TRUE(check.succeeded());
}
