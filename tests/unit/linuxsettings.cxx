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

#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include <gtest/gtest.h>

#include <core/Configuration.h>
#include <rfb/SSecurityPlain.h>
#include <rfb/SSecurityVncAuth.h>
#include <rfb/SecurityServer.h>

#include <HeraldSettings.h>

using namespace herald::settings;

static core::StringParameter hsString("HsString", "", "");
static core::IntParameter hsInt("HsInt", "", 0);
static core::BoolParameter hsBool("HsBool", "", false);
static core::StringParameter hsLocked("HsLocked", "", "default");
static core::StringParameter hsUserOnly("HsUserOnly", "", "");
static core::StringParameter hsFile("HsFile", "", "");

TEST(HeraldSettings, parses)
{
  std::set<std::string> enforced;
  std::vector<Problem> problems;
  EXPECT_TRUE(apply("# comment\n\n  HsString = two words  \r\n"
                    "hsint=42\nHsBool=1", "t", false, &enforced,
                    &problems));
  EXPECT_TRUE(problems.empty());
  EXPECT_STREQ((const char*)hsString, "two words");
  EXPECT_EQ((int)hsInt, 42);
  EXPECT_TRUE((bool)hsBool);
  EXPECT_TRUE(enforced.empty());
}

TEST(HeraldSettings, problems)
{
  std::set<std::string> enforced;
  std::vector<Problem> problems;

  // An unknown name: a warning only
  EXPECT_TRUE(apply("NoSuchSetting=1", "t", false, &enforced, &problems));
  ASSERT_EQ(problems.size(), 1u);
  EXPECT_FALSE(problems[0].fatal);
  EXPECT_EQ(problems[0].where, "t:1");

  // Not Name=value, or a value the setting refuses: fatal
  problems.clear();
  EXPECT_FALSE(apply("HsString\n=x\nHsInt=many", "t", false, &enforced,
                     &problems));
  ASSERT_EQ(problems.size(), 3u);
  for (const Problem& p : problems)
    EXPECT_TRUE(p.fatal);
  EXPECT_EQ(problems[2].where, "t:3");
}

TEST(HeraldSettings, enforced)
{
  std::set<std::string> enforced;
  std::vector<Problem> problems;

  EXPECT_TRUE(apply("HsLocked=admin", "/etc", true, &enforced, &problems));
  EXPECT_EQ(enforced.count("hslocked"), 1u);

  // The user's file can't change it (any case), and says so
  EXPECT_TRUE(apply("HSLOCKED=user\nHsUserOnly=mine", "user", false,
                    &enforced, &problems));
  ASSERT_EQ(problems.size(), 1u);
  EXPECT_FALSE(problems[0].fatal);
  EXPECT_STREQ((const char*)hsLocked, "admin");
  EXPECT_STREQ((const char*)hsUserOnly, "mine");

  // Nor can the command line
  const char* argv[] = {"prog", "-HsLocked=cmd", "-HsUserOnly=cmd"};
  for (int i = 1; i < 3; i++)
    core::Configuration::handleParamArg(3, (char**)argv, i);
  EXPECT_STREQ((const char*)hsLocked, "admin");
  EXPECT_STREQ((const char*)hsUserOnly, "cmd");
}

class SettingsFile : public ::testing::Test {
protected:
  void SetUp() override {
    char tmpl[] = "/tmp/hvsettingsXXXXXX";
    ASSERT_NE(mkdtemp(tmpl), nullptr);
    dir = tmpl;
    chmod(dir.c_str(), 0755);
    path = dir + "/server";
    FILE* f = fopen(path.c_str(), "w");
    ASSERT_NE(f, nullptr);
    fputs("HsFile=from file\n", f);
    fclose(f);
    chmod(path.c_str(), 0644);
    hsFile.setParam("");
  }
  void TearDown() override {
    unlink(path.c_str());
    rmdir(dir.c_str());
  }
  std::string dir, path;
};

TEST_F(SettingsFile, userFile)
{
  EXPECT_TRUE(loadFile(path, false));
  EXPECT_STREQ((const char*)hsFile, "from file");
}

TEST_F(SettingsFile, missingIsFine)
{
  EXPECT_TRUE(loadFile(dir + "/nothing", false));
}

TEST_F(SettingsFile, writableByOthers)
{
  chmod(path.c_str(), 0666);
  EXPECT_FALSE(loadFile(path, false));
  chmod(path.c_str(), 0620);
  EXPECT_FALSE(loadFile(path, false));
  EXPECT_STREQ((const char*)hsFile, "");
}

TEST_F(SettingsFile, folderWritableByOthers)
{
  chmod(dir.c_str(), 0777);
  EXPECT_FALSE(loadFile(path, false));
  EXPECT_STREQ((const char*)hsFile, "");
}

TEST_F(SettingsFile, systemFileMustBeRoots)
{
  if (getuid() == 0)
    GTEST_SKIP() << "running as root";
  EXPECT_FALSE(loadFile(path, true));
  EXPECT_STREQ((const char*)hsFile, "");
}

TEST_F(SettingsFile, notARegularFile)
{
  EXPECT_FALSE(loadFile(dir, false));
}

TEST(HeraldSettings, configured)
{
  // Pull the servers' login settings into this program, as a server has
  // them
  ASSERT_STREQ(rfb::PasswordValidator::plainUsers.getName(), "PlainUsers");
  ASSERT_STREQ(rfb::SSecurityVncAuth::vncAuthPasswdFile.getName(),
               "PasswordFile");
  ASSERT_STREQ(rfb::SecurityServer::secTypes.getName(), "SecurityTypes");

  // Nothing set: the server's own defaults have no way to log in
  EXPECT_FALSE(configured());

  ASSERT_TRUE(core::Configuration::setParam("PlainUsers", "alice"));
  EXPECT_TRUE(configured());
  ASSERT_TRUE(core::Configuration::setParam("PlainUsers", ""));
  EXPECT_FALSE(configured());

  ASSERT_TRUE(core::Configuration::setParam("SecurityTypes", "TLSVnc,None"));
  EXPECT_TRUE(configured());
  ASSERT_TRUE(core::Configuration::setParam("SecurityTypes", "VncAuth"));
  EXPECT_FALSE(configured());

  // A password file that isn't there isn't a way in
  ASSERT_TRUE(core::Configuration::setParam("PasswordFile",
                                            "/nonexistent/passwd"));
  EXPECT_FALSE(configured());
  ASSERT_TRUE(core::Configuration::setParam("PasswordFile", ""));

  if (core::Configuration::getParam("PasswordHash")) {
    ASSERT_TRUE(core::Configuration::setParam("PasswordHash", "x"));
    EXPECT_TRUE(configured());
    ASSERT_TRUE(core::Configuration::setParam("PasswordHash", ""));
  }
}
