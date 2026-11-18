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

#include <map>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <rfb/PasswordHash.h>
#include <rfb/obfuscate.h>

#include "../../win/setup/ApplyPlan.h"

using namespace hvsetup;
using namespace herald::setup;

// ---- the registry and the machine, in memory -------------------------------

class MemoryStore : public Store {
public:
  typedef std::pair<int, std::pair<std::string, std::string>> Id;
  std::map<Id, Value> values;
  // Writes that fail, counted from the first (1-based); 0 for none
  int failOnWrite = 0;
  int writes = 0;

  static Id id(Hive h, const std::string& k, const std::string& n) {
    return Id((int)h, std::make_pair(k, n));
  }
  bool get(Hive h, const std::string& k, const std::string& n, Value* out) override {
    auto it = values.find(id(h, k, n));
    if (it == values.end()) return false;
    *out = it->second;
    return true;
  }
  bool set(Hive h, const std::string& k, const std::string& n, const Value& v) override {
    if (++writes == failOnWrite) return false;
    values[id(h, k, n)] = v;
    return true;
  }
  bool remove(Hive h, const std::string& k, const std::string& n) override {
    if (++writes == failOnWrite) return false;
    values.erase(id(h, k, n));
    return true;
  }
  const Value* at(Hive h, const std::string& k, const std::string& n) const {
    auto it = values.find(id(h, k, n));
    return it == values.end() ? nullptr : &it->second;
  }
};

class FakeEnv : public Environment {
public:
  std::set<std::string> dirs;
  std::set<std::string> openDirs;
  std::map<std::string, std::string> files;
  bool failWrite = false;
  unsigned counter = 1;

  std::string hostName() override { return "PC-0042"; }
  std::vector<std::string> addresses() override { return {"192.168.1.42", "fe80::1"}; }
  std::string now() override { return "2026-11-17 14:03:00"; }
  bool randomBytes(uint8_t* out, size_t n) override {
    for (size_t i = 0; i < n; i++) {
      counter = counter * 1103515245u + 12345u;
      out[i] = (uint8_t)(counter >> 16);
    }
    return true;
  }
  bool directoryExists(const std::string& p) override { return dirs.count(p) > 0; }
  bool directoryIsOpen(const std::string& p) override { return openDirs.count(p) > 0; }
  bool writeFile(const std::string& p, const std::string& t) override {
    if (failWrite) return false;
    files[p] = t;
    return true;
  }
  bool removeFile(const std::string& p) override { return files.erase(p) > 0; }
};

static const unsigned Quick = 1000;

static Plan planOf(std::vector<std::string> args, bool upgrade = false)
{
  Inputs in;
  in.upgrade = upgrade;
  std::string config;
  std::vector<Problem> p;
  EXPECT_TRUE(parseArguments(args, &in.arguments, &config, &p));
  Plan plan;
  EXPECT_TRUE(resolve(in, &plan, &p)) << (p.empty() ? "" : p[0].message);
  return plan;
}

static Options quick()
{
  Options o;
  o.hashIterations = Quick;
  return o;
}

static const char* S = SettingsKey;

// ---- tests -----------------------------------------------------------------------

TEST(ApplyPlan, aLongPasswordIsStoredOnlyAsAHash)
{
  MemoryStore st;
  FakeEnv env;
  Result r = apply(planOf({"/Password=a long enough one"}), st, env, quick());
  ASSERT_EQ(r.code, Ok) << r.message;

  const Value* h = st.at(Hive::Machine, S, "PasswordHash");
  ASSERT_NE(h, nullptr);
  EXPECT_EQ(h->kind, Value::String);
  EXPECT_TRUE(rfb::checkPasswordHash(h->str.c_str(), "a long enough one"));
  EXPECT_FALSE(rfb::checkPasswordHash(h->str.c_str(), "another one"));
  // the password itself is nowhere
  for (const auto& kv : st.values) {
    EXPECT_EQ(kv.second.str.find("a long enough one"), std::string::npos);
    EXPECT_EQ(kv.second.bin.size(), 0u) << "no classic password";
  }
  for (const std::string& l : r.log)
    EXPECT_EQ(l.find("a long enough one"), std::string::npos);
}

TEST(ApplyPlan, settingsAreTypedTheWayTheServerReadsThem)
{
  MemoryStore st;
  FakeEnv env;
  ASSERT_EQ(apply(planOf({"/Password=a long enough one", "/Port=5901",
                          "/S:NotificationSeconds=7"}), st, env, quick()).code, Ok);
  const Value* v;
  ASSERT_NE(v = st.at(Hive::Machine, S, "AccessMode"), nullptr);
  EXPECT_EQ(v->kind, Value::String);
  EXPECT_EQ(v->str, "AllowUnlessRefused");
  ASSERT_NE(v = st.at(Hive::Machine, S, "ShowBanner"), nullptr);
  EXPECT_EQ(v->kind, Value::Dword);
  EXPECT_EQ(v->dword, 1u);
  ASSERT_NE(v = st.at(Hive::Machine, S, "PortNumber"), nullptr);
  EXPECT_EQ(v->kind, Value::Dword);
  EXPECT_EQ(v->dword, 5901u);
  ASSERT_NE(v = st.at(Hive::Machine, S, "NotificationSeconds"), nullptr);
  EXPECT_EQ(v->dword, 7u);
  ASSERT_NE(v = st.at(Hive::Machine, S, "SecurityTypes"), nullptr);
  EXPECT_EQ(v->str, "RA2_256,RA2");
  // nothing went to the user's key
  for (const auto& kv : st.values)
    EXPECT_EQ(kv.first.first, (int)Hive::Machine);
}

TEST(ApplyPlan, aGivenHashIsCopiedAsIs)
{
  MemoryStore st;
  FakeEnv env;
  std::string h = rfb::makePasswordHash("from the settings tool", Quick);
  ASSERT_EQ(apply(planOf({"/PasswordHash=" + h}), st, env, quick()).code, Ok);
  EXPECT_EQ(st.at(Hive::Machine, S, "PasswordHash")->str, h);
}

TEST(ApplyPlan, theReadOnlyHashIsStoredToo)
{
  MemoryStore st;
  FakeEnv env;
  std::string h = rfb::makePasswordHash("full one here", Quick);
  std::string ro = rfb::makePasswordHash("just watching", Quick);
  ASSERT_EQ(apply(planOf({"/PasswordHash=" + h, "/ReadOnlyPasswordHash=" + ro}),
                  st, env, quick()).code, Ok);
  EXPECT_EQ(st.at(Hive::Machine, S, "ReadOnlyPasswordHash")->str, ro);
}

TEST(ApplyPlan, aRandomPasswordIsHashedAndRecordedWithTheHostAndAddresses)
{
  MemoryStore st;
  FakeEnv env;
  env.dirs.insert("\\\\srv\\pw");
  Result r = apply(planOf({"/RandomPassword", "/PasswordDir=\\\\srv\\pw", "/Port=5901"}),
                   st, env, quick());
  ASSERT_EQ(r.code, Ok) << r.message;
  ASSERT_EQ(env.files.size(), 1u);
  EXPECT_EQ(r.recordFile, "\\\\srv\\pw\\PC-0042.csv");
  const std::string& text = env.files.begin()->second;
  EXPECT_NE(text.find("host,addresses,port,password,time"), std::string::npos);
  EXPECT_NE(text.find("\"PC-0042\""), std::string::npos);
  EXPECT_NE(text.find("192.168.1.42;fe80::1"), std::string::npos);
  EXPECT_NE(text.find("\"5901\""), std::string::npos);
  EXPECT_NE(text.find("2026-11-17 14:03:00"), std::string::npos);

  // The recorded password is the one that was stored, and is long
  size_t a = text.find("\"", text.find("5901") + 5);
  size_t b = text.find("\"", a + 1);
  std::string pw = text.substr(a + 1, b - a - 1);
  EXPECT_GE(pw.size(), 20u);
  EXPECT_TRUE(rfb::checkPasswordHash(st.at(Hive::Machine, S, "PasswordHash")->str.c_str(),
                                     pw.c_str()));
  // The log never holds it
  for (const std::string& l : r.log)
    EXPECT_EQ(l.find(pw), std::string::npos);
}

TEST(ApplyPlan, aRandomPasswordHasNoLookAlikes)
{
  FakeEnv env;
  for (int i = 0; i < 50; i++) {
    std::string pw = makeRandomPassword(env, 20);
    ASSERT_EQ(pw.size(), 20u);
    EXPECT_EQ(pw.find_first_of("0O1lI"), std::string::npos) << pw;
    EXPECT_EQ(pw.find_first_not_of(
      "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789"), std::string::npos);
  }
  EXPECT_NE(makeRandomPassword(env, 20), makeRandomPassword(env, 20));
}

TEST(ApplyPlan, eachMachineGetsItsOwnPassword)
{
  FakeEnv env;
  std::set<std::string> seen;
  for (int i = 0; i < 100; i++)
    seen.insert(makeRandomPassword(env, 20));
  EXPECT_EQ(seen.size(), 100u);
}

TEST(ApplyPlan, aLegacyRandomPasswordIsEightClassicCharacters)
{
  MemoryStore st;
  FakeEnv env;
  env.dirs.insert("D:\\pw");
  Result r = apply(planOf({"/Profile=legacy", "/RandomPassword", "/PasswordDir=D:\\pw"}),
                   st, env, quick());
  ASSERT_EQ(r.code, Ok) << r.message;
  const Value* v = st.at(Hive::Machine, S, "Password");
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->kind, Value::Binary);
  ASSERT_EQ(v->bin.size(), 8u);
  std::string back = rfb::deobfuscate(v->bin.data(), v->bin.size());
  EXPECT_EQ(back.size(), 8u);
  EXPECT_NE(env.files.begin()->second.find("\"" + back + "\""), std::string::npos);
  EXPECT_EQ(st.at(Hive::Machine, S, "PasswordHash"), nullptr);
  EXPECT_EQ(st.at(Hive::Machine, S, "SecurityTypes")->str, "VncAuth");
}

TEST(ApplyPlan, theClassicPasswordIsObfuscatedAndNeverCutShort)
{
  MemoryStore st;
  FakeEnv env;
  ASSERT_EQ(apply(planOf({"/Profile=legacy", "/LegacyPassword=abc12345"}),
                  st, env, quick()).code, Ok);
  const Value* v = st.at(Hive::Machine, S, "Password");
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(rfb::deobfuscate(v->bin.data(), v->bin.size()), "abc12345");
}

TEST(ApplyPlan, lockedDownLeavesNoSharedPassword)
{
  MemoryStore st;
  FakeEnv env;
  // An earlier install had both
  st.set(Hive::Machine, S, "Password", Value::ofBinary(std::vector<uint8_t>(8, 1)));
  st.set(Hive::Machine, S, "PasswordHash", Value::ofString("old"));
  st.set(Hive::Machine, S, "ReadOnlyPasswordHash", Value::ofString("old"));
  ASSERT_EQ(apply(planOf({"/Profile=locked"}), st, env, quick()).code, Ok);
  EXPECT_EQ(st.at(Hive::Machine, S, "Password"), nullptr);
  EXPECT_EQ(st.at(Hive::Machine, S, "PasswordHash"), nullptr);
  EXPECT_EQ(st.at(Hive::Machine, S, "ReadOnlyPasswordHash"), nullptr);
  EXPECT_EQ(st.at(Hive::Machine, S, "SecurityTypes")->str, "RA2_256");
  EXPECT_EQ(st.at(Hive::Machine, S, "RA2Login")->str, "Account");
}

TEST(ApplyPlan, aNewProfileTakesTheClassicPasswordItNoLongerUsesAway)
{
  MemoryStore st;
  FakeEnv env;
  st.set(Hive::Machine, S, "Password", Value::ofBinary(std::vector<uint8_t>(8, 1)));
  ASSERT_EQ(apply(planOf({"/Password=a long enough one"}), st, env, quick()).code, Ok);
  EXPECT_EQ(st.at(Hive::Machine, S, "Password"), nullptr);
  EXPECT_NE(st.at(Hive::Machine, S, "PasswordHash"), nullptr);
}

TEST(ApplyPlan, anUpgradeWritesOnlyWhatWasGiven)
{
  MemoryStore st;
  FakeEnv env;
  st.set(Hive::Machine, S, "AccessMode", Value::ofString("Unattended"));
  st.set(Hive::Machine, S, "Password", Value::ofBinary(std::vector<uint8_t>(8, 1)));
  size_t before = st.values.size();
  Result r = apply(planOf({"/S:ShowBanner=0"}, true), st, env, quick());
  ASSERT_EQ(r.code, Ok) << r.message;
  EXPECT_EQ(st.values.size(), before + 1);
  EXPECT_EQ(st.at(Hive::Machine, S, "AccessMode")->str, "Unattended");
  EXPECT_NE(st.at(Hive::Machine, S, "Password"), nullptr);
  EXPECT_EQ(st.at(Hive::Machine, S, "ShowBanner")->dword, 0u);
}

TEST(ApplyPlan, policiesGoToTheMachineKeyTypedForThePolicyReader)
{
  MemoryStore st;
  FakeEnv env;
  ASSERT_EQ(apply(planOf({"/Password=a long enough one", "/P:AccessMode=NotifyOnly",
                          "/P:AllowSeconds=15", "/P:ShowBanner=1"}),
                  st, env, quick()).code, Ok);
  EXPECT_EQ(st.at(Hive::Machine, PolicyKey, "AccessMode")->kind, Value::String);
  // a DWORD: a text "15" would be an invalid policy and count as unset
  EXPECT_EQ(st.at(Hive::Machine, PolicyKey, "AllowSeconds")->kind, Value::Dword);
  EXPECT_EQ(st.at(Hive::Machine, PolicyKey, "AllowSeconds")->dword, 15u);
  EXPECT_EQ(st.at(Hive::Machine, PolicyKey, "ShowBanner")->kind, Value::Dword);
}

TEST(ApplyPlan, userModeWritesTheUsersKeyAndAutostart)
{
  MemoryStore st;
  FakeEnv env;
  Options o = quick();
  o.serverExe = "C:\\Program Files\\HeraldVNC Server\\heraldvnc-server.exe";
  ASSERT_EQ(apply(planOf({"/Password=a long enough one", "/Mode=user"}), st, env, o).code, Ok);
  EXPECT_NE(st.at(Hive::User, S, "AccessMode"), nullptr);
  EXPECT_NE(st.at(Hive::User, S, "PasswordHash"), nullptr);
  EXPECT_EQ(st.at(Hive::Machine, S, "AccessMode"), nullptr);
  const Value* run = st.at(Hive::User, RunKey, RunValue);
  ASSERT_NE(run, nullptr);
  EXPECT_EQ(run->str, "\"" + o.serverExe + "\" -noconsole");

  // turned off again
  MemoryStore st2;
  ASSERT_EQ(apply(planOf({"/Password=a long enough one", "/Mode=user", "/Autostart=0"}),
                  st2, env, o).code, Ok);
  EXPECT_EQ(st2.at(Hive::User, RunKey, RunValue), nullptr);
}

TEST(ApplyPlan, theTwoHalvesDoTheirOwnKeys)
{
  FakeEnv env;
  Plan plan = planOf({"/Password=a long enough one", "/Mode=user", "/P:AllowSeconds=15"});
  Options machine = quick(), user = quick();
  machine.part = Part::Machine;
  user.part = Part::User;
  user.serverExe = "C:\\hv.exe";

  MemoryStore m;
  ASSERT_EQ(apply(plan, m, env, machine).code, Ok);
  // user mode: the machine half has only the policy
  EXPECT_NE(m.at(Hive::Machine, PolicyKey, "AllowSeconds"), nullptr);
  EXPECT_EQ(m.at(Hive::User, S, "AccessMode"), nullptr);
  for (const auto& kv : m.values)
    EXPECT_EQ(kv.first.first, (int)Hive::Machine);

  MemoryStore u;
  ASSERT_EQ(apply(plan, u, env, user).code, Ok);
  EXPECT_NE(u.at(Hive::User, S, "AccessMode"), nullptr);
  EXPECT_EQ(u.at(Hive::Machine, PolicyKey, "AllowSeconds"), nullptr);

  // service mode: the user half has nothing
  MemoryStore n;
  Plan svc = planOf({"/Password=a long enough one"});
  ASSERT_EQ(apply(svc, n, env, user).code, Ok);
  EXPECT_TRUE(n.values.empty());
}

TEST(ApplyPlan, aFailedWriteRestoresWhatWasThere)
{
  FakeEnv env;
  env.dirs.insert("D:\\pw");
  MemoryStore st;
  st.set(Hive::Machine, S, "AccessMode", Value::ofString("Unattended"));
  st.set(Hive::Machine, S, "ShowBanner", Value::ofDword(0));
  st.writes = 0;
  std::map<MemoryStore::Id, Value> before = st.values;

  // How many writes there are
  int total;
  {
    MemoryStore s = st;
    s.writes = 0;
    FakeEnv e;
    e.dirs.insert("D:\\pw");
    ASSERT_EQ(apply(planOf({"/RandomPassword", "/PasswordDir=D:\\pw"}), s, e, quick()).code, Ok);
    total = s.writes;
  }
  ASSERT_GT(total, 8);

  for (int fail = 1; fail <= total; fail++) {
    MemoryStore s = st;
    s.writes = 0;
    s.failOnWrite = fail;
    FakeEnv e;
    e.dirs.insert("D:\\pw");
    Result r = apply(planOf({"/RandomPassword", "/PasswordDir=D:\\pw"}), s, e, quick());
    ASSERT_EQ(r.code, WriteFailed) << "failing write " << fail << ": " << r.message;
    EXPECT_EQ(s.values, before) << "failing write " << fail;
    // the record of a password that was never applied is removed
    EXPECT_TRUE(e.files.empty()) << "failing write " << fail;
    EXPECT_TRUE(r.recordFile.empty());
  }
}

TEST(ApplyPlan, aRandomPasswordNeedsItsFolderOrNothingIsChanged)
{
  MemoryStore st;
  FakeEnv env;
  // no such folder
  Result r = apply(planOf({"/RandomPassword", "/PasswordDir=D:\\nowhere"}), st, env, quick());
  EXPECT_EQ(r.code, RecordFailed);
  EXPECT_TRUE(st.values.empty());
  // the folder is there but the file can't be written
  env.dirs.insert("D:\\pw");
  env.failWrite = true;
  r = apply(planOf({"/RandomPassword", "/PasswordDir=D:\\pw"}), st, env, quick());
  EXPECT_EQ(r.code, RecordFailed);
  EXPECT_TRUE(st.values.empty());
}

TEST(ApplyPlan, anOpenPasswordFolderIsWarnedAbout)
{
  MemoryStore st;
  FakeEnv env;
  env.dirs.insert("D:\\pw");
  env.openDirs.insert("D:\\pw");
  Result r = apply(planOf({"/RandomPassword", "/PasswordDir=D:\\pw"}), st, env, quick());
  ASSERT_EQ(r.code, Ok);
  ASSERT_EQ(r.warnings.size(), 1u);
  EXPECT_NE(r.warnings[0].find("ordinary users"), std::string::npos);
}

TEST(ApplyPlan, theRecordIsCsvWithQuotesDoubled)
{
  std::string t = recordText("PC \"A\"", {"10.0.0.1"}, "5900", "pa,ss\"word", "now");
  EXPECT_NE(t.find("\"PC \"\"A\"\"\""), std::string::npos);
  EXPECT_NE(t.find("\"pa,ss\"\"word\""), std::string::npos);
}

TEST(ApplyPlan, theRecordsFileNameCannotEscapeItsFolder)
{
  struct HostEnv : FakeEnv {
    std::string hostName() override { return "..\\..\\evil"; }
  } env;
  env.dirs.insert("D:\\pw");
  MemoryStore st;
  Result r = apply(planOf({"/RandomPassword", "/PasswordDir=D:\\pw"}), st, env, quick());
  ASSERT_EQ(r.code, Ok);
  EXPECT_EQ(r.recordFile.find("D:\\pw\\"), 0u);
  EXPECT_EQ(r.recordFile.find("evil.csv"), r.recordFile.size() - 8);
  EXPECT_EQ(r.recordFile.substr(6).find('\\'), std::string::npos) << r.recordFile;
}

TEST(ApplyPlan, applyingTwiceChangesNothingMore)
{
  FakeEnv env;
  MemoryStore st;
  std::string h = rfb::makePasswordHash("stable one here", Quick);
  Plan plan = planOf({"/PasswordHash=" + h});
  ASSERT_EQ(apply(plan, st, env, quick()).code, Ok);
  auto once = st.values;
  ASSERT_EQ(apply(plan, st, env, quick()).code, Ok);
  EXPECT_EQ(st.values, once);
}

TEST(ApplyPlan, theSecretNeverReachesTheLog)
{
  MemoryStore st;
  FakeEnv env;
  Result r = apply(planOf({"/Profile=legacy", "/LegacyPassword=sEcr3t99"}), st, env, quick());
  ASSERT_EQ(r.code, Ok);
  for (const std::string& l : r.log)
    EXPECT_EQ(l.find("sEcr3t"), std::string::npos);
  EXPECT_EQ(r.message.find("sEcr3t"), std::string::npos);
}
