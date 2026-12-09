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

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <herald/Setup.h>

using namespace herald::setup;

static const char* GoodHash =
  "pbkdf2-sha256$600000$00112233445566778899aabbccddeeff$"
  "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff";

static Layer ini(const std::string& text, std::vector<Problem>* p = nullptr)
{
  Layer l;
  std::vector<Problem> local;
  EXPECT_TRUE(parseIni(text, &l, p ? p : &local));
  return l;
}

static Layer args(std::vector<std::string> a)
{
  Layer l;
  std::string config;
  std::vector<Problem> p;
  EXPECT_TRUE(parseArguments(a, &l, &config, &p));
  return l;
}

static bool hasCode(const std::vector<Problem>& p, int code)
{
  for (const Problem& x : p)
    if (x.code == code)
      return true;
  return false;
}

static std::string allMessages(const std::vector<Problem>& p)
{
  std::string s;
  for (const Problem& x : p)
    s += x.message + "\n";
  return s;
}

// A fresh Standard install with a password, the base for the rules
static Inputs fresh(Layer arguments)
{
  Inputs in;
  in.arguments = arguments;
  return in;
}

// ---- keys and values ------------------------------------------------------

TEST(SetupKeys, findsKeysWhateverTheCase)
{
  ASSERT_NE(findKey(Section::Settings, "accessmode"), nullptr);
  EXPECT_STREQ(findKey(Section::Settings, "ACCESSMODE")->name, "AccessMode");
  EXPECT_EQ(findKey(Section::Settings, "NoSuchThing"), nullptr);
  EXPECT_EQ(findKey(Section::Settings, "Password"), nullptr);
  EXPECT_NE(findKey(Section::Install, "Password"), nullptr);
  // The policy knows only what the server reads from it
  EXPECT_NE(findKey(Section::Policy, "AccessMode"), nullptr);
  EXPECT_EQ(findKey(Section::Policy, "SecurityTypes"), nullptr);
}

TEST(SetupKeys, canonicalValues)
{
  std::string c, why;
  const KeyInfo* flag = findKey(Section::Settings, "ShowBanner");
  for (const char* t : {"1", "true", "Yes", "ON"}) {
    ASSERT_TRUE(canonicalValue(*flag, t, &c, &why)) << t;
    EXPECT_EQ(c, "1");
  }
  for (const char* f : {"0", "False", "no", "off"}) {
    ASSERT_TRUE(canonicalValue(*flag, f, &c, &why)) << f;
    EXPECT_EQ(c, "0");
  }
  EXPECT_FALSE(canonicalValue(*flag, "maybe", &c, &why));

  const KeyInfo* num = findKey(Section::Settings, "AllowSeconds");
  ASSERT_TRUE(canonicalValue(*num, " 15 ", &c, &why));
  EXPECT_EQ(c, "15");
  EXPECT_FALSE(canonicalValue(*num, "2", &c, &why));
  EXPECT_FALSE(canonicalValue(*num, "61", &c, &why));
  EXPECT_FALSE(canonicalValue(*num, "ten", &c, &why));
  EXPECT_FALSE(canonicalValue(*num, "-5", &c, &why));
  EXPECT_FALSE(canonicalValue(*num, "", &c, &why));

  const KeyInfo* mode = findKey(Section::Settings, "AccessMode");
  ASSERT_TRUE(canonicalValue(*mode, "requirereject", &c, &why));
  EXPECT_EQ(c, "RequireReject");
  EXPECT_FALSE(canonicalValue(*mode, "Require", &c, &why));

  const KeyInfo* list = findKey(Section::Settings, "SecurityTypes");
  ASSERT_TRUE(canonicalValue(*list, "ra2_256; ra2 ,", &c, &why));
  EXPECT_EQ(c, "RA2_256,RA2");
  EXPECT_FALSE(canonicalValue(*list, "RA2,Bogus", &c, &why));
  EXPECT_FALSE(canonicalValue(*list, "", &c, &why));

  // A list of free text may be empty
  const KeyInfo* gw = findKey(Section::Settings, "TrustedGateways");
  ASSERT_TRUE(canonicalValue(*gw, "", &c, &why));
  EXPECT_EQ(c, "");
}

TEST(SetupKeys, controlCharactersAreRefused)
{
  std::string c, why;
  const KeyInfo* t = findKey(Section::Install, "Firewall");
  EXPECT_FALSE(canonicalValue(*t, std::string("a\x01" "b"), &c, &why));
}

// ---- ini ------------------------------------------------------------------

TEST(SetupIni, readsSectionsAndCanonicalisesTheSpelling)
{
  Layer l = ini(
    "; a comment\r\n# another\r\n\r\n"
    "[install]\r\nprofile = legacy\r\nport=5901\r\n"
    "[SETTINGS]\r\naccessmode=notifyonly\r\nSHOWBANNER=off\r\n"
    "[Policy]\r\nAllowSeconds=20\r\n");
  EXPECT_EQ(l.install["Profile"], "Legacy");
  EXPECT_EQ(l.install["Port"], "5901");
  EXPECT_EQ(l.settings["AccessMode"], "NotifyOnly");
  EXPECT_EQ(l.settings["ShowBanner"], "0");
  EXPECT_EQ(l.policy["AllowSeconds"], "20");
}

TEST(SetupIni, acceptsWhatNotepadSaves)
{
  const std::string body = "[Settings]\r\nAccessMode=Unattended\r\n";
  // UTF-8 with a mark
  EXPECT_EQ(ini("\xEF\xBB\xBF" + body).settings["AccessMode"], "Unattended");
  // UTF-16 little and big endian, with a mark
  std::string le = "\xFF\xFE", be = "\xFE\xFF";
  for (char c : body) {
    le += c; le += '\0';
    be += '\0'; be += c;
  }
  EXPECT_EQ(ini(le).settings["AccessMode"], "Unattended");
  EXPECT_EQ(ini(be).settings["AccessMode"], "Unattended");
  // UTF-16 without a mark
  std::string bare;
  for (char c : body) { bare += c; bare += '\0'; }
  EXPECT_EQ(ini(bare).settings["AccessMode"], "Unattended");
  // Old Mac and plain LF line ends
  EXPECT_EQ(ini("[Settings]\nAccessMode=Unattended\n").settings["AccessMode"],
            "Unattended");
}

TEST(SetupIni, binaryIsNotText)
{
  Layer l;
  std::vector<Problem> p;
  EXPECT_FALSE(parseIni(std::string("MZ\x90\x00\x03\x00", 6), &l, &p));
  EXPECT_TRUE(hasCode(p, IniUnreadable));
}

TEST(SetupIni, everyProblemIsReportedWithItsLineAndCode)
{
  Layer l;
  std::vector<Problem> p;
  EXPECT_FALSE(parseIni(
    "Stray=1\n"                    // 1: outside a section
    "[Settings]\n"
    "NoSuchKey=1\n"                // 3: unknown
    "AllowSeconds=1000\n"          // 4: bad value
    "AccessMode=Unattended\n"
    "AccessMode=NotifyOnly\n"      // 6: twice
    "just words\n"                 // 7: not key=value
    "[Bogus]\n"                    // 8: unknown section
    "[Install]\n"
    "Password=secret-value-1\n"
    "Port=99999\n", &l, &p));      // 11: bad value
  EXPECT_TRUE(hasCode(p, IniUnreadable));
  EXPECT_TRUE(hasCode(p, UnknownKey));
  EXPECT_TRUE(hasCode(p, BadValue));
  EXPECT_GE(p.size(), 6u);
  std::string all = allMessages(p);
  EXPECT_NE(all.find("line 3"), std::string::npos);
  EXPECT_NE(all.find("NoSuchKey"), std::string::npos);
  EXPECT_NE(all.find("line 4"), std::string::npos);
  EXPECT_NE(all.find("line 11"), std::string::npos);
}

TEST(SetupIni, aSecretNeverAppearsInAMessage)
{
  Layer l;
  std::vector<Problem> p;
  // The same key twice: the message names the key, not the value
  parseIni("[Install]\nPassword=hunter2-hunter2\nPassword=other-secret-1\n",
           &l, &p);
  ASSERT_FALSE(p.empty());
  EXPECT_EQ(allMessages(p).find("hunter2"), std::string::npos);
  EXPECT_EQ(allMessages(p).find("other-secret"), std::string::npos);
  // And a value that is refused
  p.clear();
  Layer m;
  parseIni(std::string("[Install]\nPassword=top-secret-\x01-value\n"), &m, &p);
  ASSERT_FALSE(p.empty());
  EXPECT_EQ(allMessages(p).find("top-secret"), std::string::npos) << allMessages(p);
}

TEST(SetupIni, aPasswordKeepsItsSpacesAndAnEqualsSign)
{
  Layer l = ini("[Install]\nPassword= a pass=word with spaces \n");
  EXPECT_EQ(l.install["Password"], " a pass=word with spaces ");
}

// ---- arguments --------------------------------------------------------------

TEST(SetupArgs, installOptionsSettingsAndPolicies)
{
  Layer l;
  std::string config;
  std::vector<Problem> p;
  ASSERT_TRUE(parseArguments(
    {"/Profile=legacy", "/PORT=5901", "/RandomPassword", "/S:ShowBanner=0",
     "/p:AllowSeconds=15", "/CONFIG=\\\\srv\\share\\hv.ini"},
    &l, &config, &p));
  EXPECT_EQ(l.install["Profile"], "Legacy");
  EXPECT_EQ(l.install["Port"], "5901");
  EXPECT_EQ(l.install["RandomPassword"], "1");
  EXPECT_EQ(l.settings["ShowBanner"], "0");
  EXPECT_EQ(l.policy["AllowSeconds"], "15");
  EXPECT_EQ(config, "\\\\srv\\share\\hv.ini");
  EXPECT_TRUE(l.install.count("Config") == 0);
}

TEST(SetupArgs, theInstallersOwnSwitchesAreLeftAlone)
{
  Layer l;
  std::string config;
  std::vector<Problem> p;
  ASSERT_TRUE(parseArguments(
    {"/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/DIR=C:\\HV",
     "/LOG=C:\\log.txt", "/SP-", "/ALLUSERS", "/CURRENTUSER", "/NOICONS",
     "/CLOSEAPPLICATIONS", "/NORESTARTAPPLICATIONS", "/LANG=english",
     "/SL5=\"$1A2B,1234,121344,C:\\\\x.exe\"", "/SPAWNWND=$123", "/NOTIFYWND=$456", "/FIRSTWND=$789", "/INITPROCWND=$1", "/SECONDPHASE=C:\\x.exe",
     "/Profile=standard"}, &l, &config, &p));
  EXPECT_TRUE(l.settings.empty());
  EXPECT_EQ(l.install.size(), 1u);
}

TEST(SetupArgs, aStrayWordAnUnknownNameAndAMissingValueAreErrors)
{
  Layer l;
  std::string config;
  std::vector<Problem> p;
  EXPECT_FALSE(parseArguments({"stray", "/Nonsense=1", "/Port"}, &l, &config, &p));
  EXPECT_TRUE(hasCode(p, UsageError));
  EXPECT_TRUE(hasCode(p, UnknownKey));
  EXPECT_TRUE(hasCode(p, BadValue));
  EXPECT_EQ(p.size(), 3u);
}

TEST(SetupArgs, aBadValueNamesTheArgument)
{
  Layer l;
  std::string config;
  std::vector<Problem> p;
  EXPECT_FALSE(parseArguments({"/Port=99999"}, &l, &config, &p));
  ASSERT_EQ(p.size(), 1u);
  EXPECT_EQ(p[0].code, BadValue);
  EXPECT_NE(p[0].message.find("/Port"), std::string::npos);
}

// ---- profiles -----------------------------------------------------------------

TEST(SetupProfiles, lockedDownIsAccountsOnly)
{
  Layer l = profileLayer(Profile::Locked);
  EXPECT_EQ(l.settings["AccessMode"], "RequireReject");
  EXPECT_EQ(l.settings["SecurityTypes"], "RA2_256");
  EXPECT_EQ(l.settings["RA2Login"], "Account");
  EXPECT_EQ(l.settings["RequireUsername"], "1");
  EXPECT_EQ(l.settings["RequireNamedUsers"], "1");
}

TEST(SetupProfiles, standardOffersTheLongPasswordAndAccounts)
{
  Layer l = profileLayer(Profile::Standard);
  EXPECT_EQ(l.settings["AccessMode"], "AllowUnlessRefused");
  EXPECT_EQ(l.settings["AllowSeconds"], "10");
  EXPECT_EQ(l.settings["SecurityTypes"], "RA2_256,RA2");
  EXPECT_EQ(l.settings["RA2Login"], "Account,VncPassword");
}

TEST(SetupProfiles, legacyIsTheClassicPasswordAndSaysSo)
{
  Layer l = profileLayer(Profile::Legacy);
  EXPECT_EQ(l.settings["AccessMode"], "NotifyOnly");
  EXPECT_EQ(l.settings["SecurityTypes"], "VncAuth");
}

TEST(SetupProfiles, everyProfileValueIsAValidValue)
{
  // A profile can't set something the ini would refuse
  for (Profile p : {Profile::Locked, Profile::Standard, Profile::Legacy}) {
    for (const auto& kv : profileLayer(p).settings) {
      const KeyInfo* k = findKey(Section::Settings, kv.first);
      ASSERT_NE(k, nullptr) << kv.first;
      std::string c, why;
      ASSERT_TRUE(canonicalValue(*k, kv.second, &c, &why))
        << kv.first << "=" << kv.second << ": " << why;
      EXPECT_EQ(c, kv.second) << kv.first;
    }
  }
}

TEST(SetupProfiles, noProfileKeepsTheBannerOn)
{
  for (Profile p : {Profile::Locked, Profile::Standard, Profile::Legacy})
    EXPECT_EQ(profileLayer(p).settings["ShowBanner"], "1");
}

// ---- resolving --------------------------------------------------------------

static bool resolveOk(const Inputs& in, Plan* plan, std::vector<Problem>* p)
{
  return resolve(in, plan, p);
}

TEST(SetupResolve, aFreshInstallWithAPasswordIsStandard)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Password=a long enough one"})), &plan, &p))
    << allMessages(p);
  EXPECT_EQ(plan.profile, Profile::Standard);
  EXPECT_TRUE(plan.profileApplied);
  EXPECT_EQ(plan.settings["AccessMode"], "AllowUnlessRefused");
  EXPECT_EQ(plan.settings["PortNumber"], "5900");
  EXPECT_EQ(plan.install["Port"], "5900");
  EXPECT_EQ(plan.install["Mode"], "Service");
  EXPECT_EQ(plan.install["Autostart"], "1");
  EXPECT_EQ(plan.firewall, "subnet");
  EXPECT_EQ(plan.password, PasswordKind::Long);
  EXPECT_EQ(plan.secret, "a long enough one");
}

TEST(SetupResolve, theSecretsAreNotInTheOptionsThatGetLogged)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Password=a long enough one"})), &plan, &p));
  for (const char* k : {"Password", "PasswordHash", "LegacyPassword",
                        "ReadOnlyPasswordHash"})
    EXPECT_EQ(plan.install.count(k), 0u) << k;
}

TEST(SetupResolve, laterLayersWin)
{
  Inputs in;
  in.ini = ini("[Install]\nPort=5901\nPassword=ini password one\n"
               "[Settings]\nAllowSeconds=20\nShowBanner=0\nNotificationSeconds=7\n");
  in.arguments = args({"/Port=5902", "/S:AllowSeconds=30"});
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(in, &plan, &p)) << allMessages(p);
  // arguments over the ini
  EXPECT_EQ(plan.install["Port"], "5902");
  EXPECT_EQ(plan.settings["PortNumber"], "5902");
  EXPECT_EQ(plan.settings["AllowSeconds"], "30");
  // the ini over the profile
  EXPECT_EQ(plan.settings["ShowBanner"], "0");
  EXPECT_EQ(plan.settings["NotificationSeconds"], "7");
  // the profile where nothing says otherwise
  EXPECT_EQ(plan.settings["AccessMode"], "AllowUnlessRefused");
}

TEST(SetupResolve, anUpgradeKeepsItsSettingsUnlessAProfileIsAsked)
{
  Inputs in;
  in.upgrade = true;
  in.existing.settings["AccessMode"] = "Unattended";
  in.existing.settings["PortNumber"] = "5950";
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(in, &plan, &p)) << allMessages(p);
  EXPECT_FALSE(plan.profileApplied);
  EXPECT_TRUE(plan.settings.empty());
  EXPECT_EQ(plan.password, PasswordKind::None);

  // keys given still apply
  in.arguments = args({"/S:ShowBanner=0"});
  ASSERT_TRUE(resolveOk(in, &plan, &p));
  EXPECT_EQ(plan.settings.size(), 1u);
  EXPECT_EQ(plan.settings["ShowBanner"], "0");

  // an explicit profile applies, with its password rules
  Inputs asked;
  asked.upgrade = true;
  asked.arguments = args({"/Profile=standard"});
  EXPECT_FALSE(resolveOk(asked, &plan, &p));
  asked.arguments = args({"/Profile=standard", "/AccountsOnly"});
  p.clear();
  ASSERT_TRUE(resolveOk(asked, &plan, &p)) << allMessages(p);
  EXPECT_TRUE(plan.profileApplied);

  // and so does Reconfigure=1
  Inputs re;
  re.upgrade = true;
  re.arguments = args({"/Reconfigure", "/AccountsOnly"});
  p.clear();
  ASSERT_TRUE(resolveOk(re, &plan, &p)) << allMessages(p);
  EXPECT_TRUE(plan.profileApplied);
}

TEST(SetupResolve, anUpgradeKeepsItsPortWithoutOne)
{
  Inputs in;
  in.upgrade = true;
  in.arguments = args({"/S:ShowBanner=0"});
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(in, &plan, &p));
  EXPECT_EQ(plan.settings.count("PortNumber"), 0u);
}

TEST(SetupResolve, unattendedSetsTheModeButKeepsTheTray)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Use=unattended", "/AccountsOnly"})), &plan, &p))
    << allMessages(p);
  EXPECT_EQ(plan.settings["AccessMode"], "Unattended");
  // nothing here turns an indicator off
  EXPECT_EQ(plan.settings["ShowBanner"], "1");
  EXPECT_EQ(plan.settings.count("ShowTrayIcon"), 0u);
}

TEST(SetupResolve, lockedDownWithNobodyAtThePCCouldNeverBeUsed)
{
  Plan plan;
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(args({"/Profile=locked", "/Use=unattended"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, Conflict));
  // an explicit Require mode with Unattended use is the same
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Use=unattended", "/AccountsOnly",
                                     "/S:AccessMode=RequireViewOnly"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, Conflict));
  // while Both is fine
  p.clear();
  EXPECT_TRUE(resolveOk(fresh(args({"/Profile=locked", "/Use=both"})), &plan, &p))
    << allMessages(p);
}

TEST(SetupResolve, guacamoleNeedsItsGatewayAndSetsTheHostsAndFirewall)
{
  Plan plan;
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(args({"/Who=guacamole", "/AccountsOnly"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, Conflict));

  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/Who=guacamole", "/Gateway=10.0.0.5",
                                    "/Password=a long enough one"})), &plan, &p))
    << allMessages(p);
  EXPECT_EQ(plan.settings["Hosts"], "+10.0.0.5,-");
  EXPECT_EQ(plan.settings["TrustedGateways"], "10.0.0.5");
  EXPECT_EQ(plan.settings["SecurityTypes"], "RA2_256,RA2,TLSPlain");
  EXPECT_EQ(plan.firewall, "10.0.0.5");

  // two gateways, and Legacy takes the classic way in
  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/Profile=legacy", "/Who=guacamole",
                                    "/Gateway=10.0.0.5, 10.0.0.6/32",
                                    "/LegacyPassword=abc12345"})), &plan, &p))
    << allMessages(p);
  EXPECT_EQ(plan.settings["Hosts"], "+10.0.0.5,+10.0.0.6/32,-");
  EXPECT_EQ(plan.settings["SecurityTypes"], "VncAuth,TLSVnc");
}

TEST(SetupResolve, theLocalNetworkAndAGatewayTogether)
{
  Plan plan;
  std::vector<Problem> p;
  // Who=both: the firewall lets in the local network and the gateway; the
  // server's own filter stays open, so a PC that moves keeps working (D81)
  ASSERT_TRUE(resolveOk(fresh(args({"/Who=both", "/Gateway=203.0.113.5,10.9.0.0/24",
                                    "/Password=a long enough one"})), &plan, &p))
    << allMessages(p);
  EXPECT_EQ(plan.firewall, "subnet,203.0.113.5,10.9.0.0/24");
  EXPECT_EQ(plan.settings.count("Hosts"), 0u);
  EXPECT_EQ(plan.settings["TrustedGateways"], "203.0.113.5,10.9.0.0/24");
  EXPECT_EQ(plan.settings["SecurityTypes"], "RA2_256,RA2,TLSPlain");
  EXPECT_FALSE(plan.firewallPublic);

  // both needs the gateway's address
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Who=both", "/AccountsOnly"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, Conflict));
}

TEST(SetupResolve, whoLeftOutIsInferredFromTheGateway)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Gateway=10.0.0.5", "/Password=a long enough one"})),
                        &plan, &p)) << allMessages(p);
  EXPECT_EQ(plan.firewall, "subnet,10.0.0.5");
  EXPECT_EQ(plan.settings["TrustedGateways"], "10.0.0.5");

  // no gateway: the local network, as before
  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/AccountsOnly"})), &plan, &p)) << allMessages(p);
  EXPECT_EQ(plan.firewall, "subnet");
  EXPECT_EQ(plan.settings.count("TrustedGateways"), 0u);

  // a gateway with Who=Network is ignored, with a warning
  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/Who=network", "/Gateway=10.0.0.5", "/AccountsOnly"})),
                        &plan, &p)) << allMessages(p);
  EXPECT_EQ(plan.firewall, "subnet");
  EXPECT_FALSE(plan.warnings.empty());
}

TEST(SetupResolve, publicNetworksAreOffUnlessAsked)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/AccountsOnly"})), &plan, &p));
  EXPECT_FALSE(plan.firewallPublic);
  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/AccountsOnly", "/PublicNetworks=1"})), &plan, &p));
  EXPECT_TRUE(plan.firewallPublic);
  // Who=Me is gone
  Layer l;
  std::string config;
  p.clear();
  EXPECT_FALSE(parseArguments({"/Who=me"}, &l, &config, &p));
  EXPECT_TRUE(hasCode(p, BadValue));
}

TEST(SetupResolve, aGatewayThatIsNotAnAddressIsRefused)
{
  Plan plan;
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(args({"/Who=guacamole", "/Gateway=guac.example.com",
                                     "/AccountsOnly"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, Conflict));
}

TEST(SetupResolve, theFirewallOptionOverridesAndIsChecked)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Firewall=any", "/AccountsOnly"})), &plan, &p));
  EXPECT_EQ(plan.firewall, "any");
  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/Firewall=192.168.1.0/24,10.1.2.3", "/AccountsOnly"})),
                        &plan, &p));
  EXPECT_EQ(plan.firewall, "192.168.1.0/24,10.1.2.3");
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Firewall=everyone", "/AccountsOnly"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, BadValue));
}

TEST(SetupResolve, allowedGroupBecomesPlainUsers)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/AllowedGroup=administrators", "/AccountsOnly"})),
                        &plan, &p));
  EXPECT_EQ(plan.settings["PlainUsers"], "@S-1-5-32-544");
  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/AllowedGroup=Helpdesk", "/AccountsOnly"})),
                        &plan, &p));
  EXPECT_EQ(plan.settings["PlainUsers"], "@S-1-5-32-544,@Helpdesk");
  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/AllowedGroup=HeraldVNC", "/AccountsOnly"})),
                        &plan, &p));
  EXPECT_EQ(plan.settings.count("PlainUsers"), 0u);
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/AllowedGroup=a,b", "/AccountsOnly"})), &plan, &p));
}

// One Windows account and nobody else, administrators included (D89, the
// install guide's "Only one account")
TEST(SetupResolve, oneAccountByName)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Profile=Locked", "/S:PlainUsers=jane"})),
                        &plan, &p));
  EXPECT_EQ(plan.settings["PlainUsers"], "jane");
  EXPECT_FALSE(hasCode(p, Conflict));
}

// ---- the password rules ---------------------------------------------------------

TEST(SetupPasswords, standardNeedsExactlyOneWay)
{
  Plan plan;
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(Layer()), &plan, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));

  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Password=a long enough one", "/RandomPassword"})),
                         &plan, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));

  for (auto a : std::vector<std::vector<std::string>>{
         {"/Password=a long enough one"}, {std::string("/PasswordHash=") + GoodHash},
         {"/RandomPassword", "/PasswordDir=C:\\\\pw"}, {"/AccountsOnly"}}) {
    p.clear();
    EXPECT_TRUE(resolveOk(fresh(args(a)), &plan, &p)) << a[0] << allMessages(p);
  }
}

TEST(SetupPasswords, theKindFollowsTheOption)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({std::string("/PasswordHash=") + GoodHash,
                                    std::string("/ReadOnlyPasswordHash=") + GoodHash})),
                        &plan, &p)) << allMessages(p);
  EXPECT_EQ(plan.password, PasswordKind::Hash);
  EXPECT_EQ(plan.hash, GoodHash);
  EXPECT_EQ(plan.readOnlyHash, GoodHash);
  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/RandomPassword", "/PasswordDir=C:\\\\pw"})), &plan, &p));
  EXPECT_EQ(plan.password, PasswordKind::Random);
  p.clear();
  ASSERT_TRUE(resolveOk(fresh(args({"/AccountsOnly"})), &plan, &p));
  EXPECT_EQ(plan.password, PasswordKind::Accounts);
  // accounts only: no password login, and every name checked
  EXPECT_EQ(plan.settings["RA2Login"], "Account");
  EXPECT_EQ(plan.settings["RequireUsername"], "1");
}

TEST(SetupPasswords, theLongPasswordHasALengthRange)
{
  Plan plan;
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(args({"/Password=short"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));
  p.clear();
  EXPECT_TRUE(resolveOk(fresh(args({"/Password=" + std::string(255, 'x')})), &plan, &p));
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Password=" + std::string(256, 'x')})), &plan, &p));
}

TEST(SetupPasswords, aHashMustLookLikeOne)
{
  Plan plan;
  std::vector<Problem> p;
  for (const char* bad : {"herald1", "pbkdf2-sha256$0$00$00", "md5$1$aa$bb"}) {
    p.clear();
    EXPECT_FALSE(resolveOk(fresh(args({std::string("/PasswordHash=") + bad})), &plan, &p))
      << bad;
    EXPECT_TRUE(hasCode(p, PasswordProblem));
  }
  EXPECT_TRUE(looksLikePasswordHash(GoodHash));
  EXPECT_FALSE(looksLikePasswordHash(std::string(GoodHash) + "0"));
}

TEST(SetupPasswords, passwordAndHashTogetherIsAnError)
{
  Plan plan;
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(args({"/Password=a long enough one",
                                     std::string("/PasswordHash=") + GoodHash})),
                         &plan, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));
}

TEST(SetupPasswords, lockedDownTakesNoSharedPassword)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Profile=locked"})), &plan, &p)) << allMessages(p);
  EXPECT_EQ(plan.password, PasswordKind::None);
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Profile=locked", "/Password=a long enough one"})),
                         &plan, &p));
  EXPECT_TRUE(hasCode(p, Conflict));
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Profile=locked", "/RandomPassword",
                                     "/PasswordDir=C:\\\\pw"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, Conflict));
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Profile=locked",
                                     std::string("/ReadOnlyPasswordHash=") + GoodHash})),
                         &plan, &p));
  EXPECT_TRUE(hasCode(p, Conflict));
}

// A script that always gives AccountsOnly and only changes the profile
TEST(SetupPasswords, lockedDownTakesAccountsOnlyAsItIs)
{
  Plan plain, given;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Profile=locked"})), &plain, &p)) << allMessages(p);
  ASSERT_TRUE(resolveOk(fresh(args({"/Profile=locked", "/AccountsOnly"})), &given, &p))
    << allMessages(p);
  EXPECT_EQ(given.password, PasswordKind::None);
  // Nothing changes but a note
  EXPECT_EQ(given.settings, plain.settings);
  EXPECT_EQ(given.policy, plain.policy);
  bool noted = false;
  for (const std::string& w : given.warnings)
    noted |= w.find("AccountsOnly changes nothing") != std::string::npos;
  EXPECT_TRUE(noted);
  // Still one way only: with a password as well it is refused
  Plan both;
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Profile=locked", "/AccountsOnly",
                                     "/Password=a long enough one"})), &both, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));
}

TEST(SetupPasswords, legacyTakesTheClassicOneOfEightOrFewer)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Profile=legacy", "/LegacyPassword=abc12345"})),
                        &plan, &p)) << allMessages(p);
  EXPECT_EQ(plan.password, PasswordKind::Classic);
  EXPECT_EQ(plan.secret, "abc12345");
  EXPECT_FALSE(plan.warnings.empty());

  // never cut short
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Profile=legacy", "/LegacyPassword=abc123456"})),
                         &plan, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));

  // the HeraldVNC password is not for Legacy
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Profile=legacy", "/Password=a long enough one"})),
                         &plan, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));

  // and Legacy needs one of its ways
  p.clear();
  EXPECT_FALSE(resolveOk(fresh(args({"/Profile=legacy"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));
}

TEST(SetupPasswords, anEmptyPasswordIsLegacyOnlyAndSaidAloud)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Profile=legacy", "/AllowEmptyPassword"})), &plan, &p))
    << allMessages(p);
  EXPECT_EQ(plan.password, PasswordKind::Empty);
  EXPECT_EQ(plan.settings["SecurityTypes"], "None");
  bool warned = false;
  for (const std::string& w : plan.warnings)
    if (w.find("No password") != std::string::npos)
      warned = true;
  EXPECT_TRUE(warned);

  for (const char* prof : {"standard", "locked"}) {
    p.clear();
    EXPECT_FALSE(resolveOk(fresh(args({std::string("/Profile=") + prof,
                                       "/AllowEmptyPassword"})), &plan, &p)) << prof;
  }
}

TEST(SetupPasswords, aRandomLegacyPasswordIsClassic)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Profile=legacy", "/RandomPassword", "/PasswordDir=C:\\\\pw"})), &plan, &p));
  EXPECT_EQ(plan.password, PasswordKind::ClassicRandom);
}

TEST(SetupResolve, everyProblemIsCollectedNotOnlyTheFirst)
{
  Plan plan;
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(args({"/Use=unattended", "/Profile=locked",
                                     "/Who=guacamole", "/Password=x"})), &plan, &p));
  // no gateway, Unattended with Locked, a password for Locked down
  EXPECT_GE(p.size(), 3u) << allMessages(p);
}

TEST(SetupResolve, aFailedResolveLeavesThePlanAlone)
{
  Plan plan;
  plan.firewall = "marker";
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(Layer()), &plan, &p));
  EXPECT_EQ(plan.firewall, "marker");
}

TEST(SetupResolve, theWizardsAnswersFillOnlyWhatIsLeftOpen)
{
  Layer top = args({"/Profile=legacy"});
  top.settings["ShowBanner"] = "0";
  Layer wiz;
  wiz.install["Profile"] = "Standard";   // given already: not replaced
  wiz.install["Use"] = "Unattended";
  wiz.settings["ShowBanner"] = "1";
  wiz.settings["AllowSeconds"] = "20";
  fillMissing(&top, wiz);
  EXPECT_EQ(top.install["Profile"], "Legacy");
  EXPECT_EQ(top.install["Use"], "Unattended");
  EXPECT_EQ(top.settings["ShowBanner"], "0");
  EXPECT_EQ(top.settings["AllowSeconds"], "20");
}

// ---- the defaults the Advanced page starts from -------------------------------

TEST(SetupDefaults, everyDefaultIsAValidValueOfItsSetting)
{
  for (const auto& kv : defaultSettings()) {
    const KeyInfo* k = findKey(Section::Settings, kv.first);
    ASSERT_NE(k, nullptr) << kv.first;
    std::string c, why;
    ASSERT_TRUE(canonicalValue(*k, kv.second, &c, &why)) << kv.first << ": " << why;
    EXPECT_EQ(c, kv.second) << kv.first;
  }
}

TEST(SetupDefaults, theProfilesChangeTheAccessModeAndTheLoginsNotTheRest)
{
  Values std_ = effectiveSettings(Profile::Standard, "Both");
  EXPECT_EQ(std_["AccessMode"], "AllowUnlessRefused");
  EXPECT_EQ(std_["AllowSeconds"], "10");
  EXPECT_EQ(std_["ShowBanner"], "1");
  Values locked = effectiveSettings(Profile::Locked, "Both");
  EXPECT_EQ(locked["AccessMode"], "RequireReject");
  EXPECT_EQ(locked["RequireNamedUsers"], "1");
  EXPECT_EQ(locked["NotificationSeconds"], "5");
  EXPECT_EQ(effectiveSettings(Profile::Legacy, "Both")["AccessMode"], "NotifyOnly");
}

TEST(SetupDefaults, nobodyAtThePCMeansUnattended)
{
  EXPECT_EQ(effectiveSettings(Profile::Standard, "Unattended")["AccessMode"], "Unattended");
  EXPECT_EQ(effectiveSettings(Profile::Standard, "unattended")["AccessMode"], "Unattended");
  EXPECT_EQ(effectiveSettings(Profile::Standard, "Attended")["AccessMode"], "AllowUnlessRefused");
}

TEST(SetupDefaults, theClipboardAndInputSettingsAreOnByDefault)
{
  Values d = defaultSettings();
  for (const char* k : {"AcceptKeyEvents", "AcceptPointerEvents", "AcceptCutText", "SendCutText"})
    EXPECT_EQ(d[k], "1") << k;
  EXPECT_EQ(d["DisableLocalInputs"], "0");
  EXPECT_EQ(d["RemoveWallpaper"], "0");
}

TEST(SetupDefaults, defaultOfFindsOneWhateverTheCase)
{
  ASSERT_NE(defaultOf("showbanner"), nullptr);
  EXPECT_STREQ(defaultOf("ShowBanner"), "1");
  EXPECT_EQ(defaultOf("Hosts"), nullptr);
}

// ---- export ----------------------------------------------------------------------

TEST(SetupExport, holdsNoSecretNorAnythingAboutThisMachine)
{
  Layer l;
  l.settings["AccessMode"] = "RequireReject";
  l.settings["ShowBanner"] = "0";
  l.settings["Log"] = "*:file:100";
  l.install["Password"] = "never-exported-1";
  l.install["PasswordHash"] = GoodHash;
  l.install["PasswordDir"] = "\\\\srv\\pw";
  l.install["Port"] = "5901";
  std::string text = exportIni(l);
  EXPECT_NE(text.find("AccessMode=RequireReject"), std::string::npos);
  EXPECT_NE(text.find("Port=5901"), std::string::npos);
  EXPECT_EQ(text.find("never-exported"), std::string::npos);
  EXPECT_EQ(text.find("pbkdf2"), std::string::npos);
  EXPECT_EQ(text.find("PasswordDir"), std::string::npos);
  EXPECT_EQ(text.find("Log="), std::string::npos);
}

TEST(SetupExport, readsBackToTheSameSettings)
{
  Layer l;
  l.settings["AccessMode"] = "AllowUnlessRefused";
  l.settings["AllowSeconds"] = "15";
  l.settings["SecurityTypes"] = "RA2_256,RA2";
  l.settings["Hosts"] = "+10.0.0.5,-";
  l.settings["ShowBanner"] = "1";
  l.install["Port"] = "5901";
  Layer back = ini(exportIni(l));
  EXPECT_EQ(back.settings, l.settings);
  EXPECT_EQ(back.install, l.install);
}

TEST(SetupExport, theHeaderSaysWhereItGoes)
{
  EXPECT_NE(exportIni(Layer()).find("/CONFIG="), std::string::npos);
}

TEST(SetupPasswords, aRandomPasswordNeedsAPlaceToBeRecorded)
{
  Plan plan;
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(args({"/RandomPassword"})), &plan, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));
  EXPECT_NE(allMessages(p).find("PasswordDir"), std::string::npos);
}

TEST(SetupPasswords, aRandomPasswordIsNotForUserMode)
{
  Plan plan;
  std::vector<Problem> p;
  EXPECT_FALSE(resolveOk(fresh(args({"/RandomPassword", "/PasswordDir=C:\\\\pw", "/Mode=user"})),
                         &plan, &p));
  EXPECT_TRUE(hasCode(p, PasswordProblem));
  EXPECT_NE(allMessages(p).find("Mode=Service"), std::string::npos);
  // while a chosen one is fine in user mode
  p.clear();
  EXPECT_TRUE(resolveOk(fresh(args({"/Password=a long enough one", "/Mode=user"})), &plan, &p))
    << allMessages(p);
}

TEST(SetupResolve, aPasswordOnTheCommandLineIsWarnedAbout)
{
  Plan plan;
  std::vector<Problem> p;
  ASSERT_TRUE(resolveOk(fresh(args({"/Password=a long enough one"})), &plan, &p));
  bool warned = false;
  for (const std::string& w : plan.warnings)
    if (w.find("command line") != std::string::npos) warned = true;
  EXPECT_TRUE(warned);
  // not when it comes from the ini
  Inputs in;
  in.ini = ini("[Install]\nPassword=a long enough one\n");
  ASSERT_TRUE(resolveOk(in, &plan, &p));
  for (const std::string& w : plan.warnings)
    EXPECT_EQ(w.find("command line"), std::string::npos);
}

TEST(SetupKeys, theTrayIconHasNoSwitch)
{
  // Nobody can turn the indicators off (D73): the setting is gone, so an ini or an
  // argument that names it is refused, not ignored
  EXPECT_EQ(findKey(Section::Settings, "ShowTrayIcon"), nullptr);
  Layer l;
  std::vector<Problem> p;
  EXPECT_FALSE(parseIni("[Settings]\nShowTrayIcon=0\n", &l, &p));
  EXPECT_TRUE(hasCode(p, UnknownKey));
  EXPECT_EQ(defaultOf("ShowTrayIcon"), nullptr);
}
