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

// Every setting the installer's ini or arguments accept must be one the
// server actually reads: strict mode refuses a mistyped name, so it must not
// accept a name that does nothing. The server's parameters are defined by
// constructors with the name as the first argument, e.g. ("ShowBanner",
// ...); they are looked for in the sources.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <dirent.h>
#include <string.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <herald/Setup.h>

#ifndef HERALD_SOURCE_DIR
#error "HERALD_SOURCE_DIR must name the source tree"
#endif

static std::string slurpDir(const std::string& dir)
{
  std::string all;
  DIR* d = opendir(dir.c_str());
  if (!d)
    return all;
  while (struct dirent* e = readdir(d)) {
    std::string n = e->d_name;
    if (n.size() > 4 && n.compare(n.size() - 4, 4, ".cxx") == 0) {
      std::ifstream f(dir + "/" + n);
      std::stringstream ss;
      ss << f.rdbuf();
      all += ss.str();
    }
  }
  closedir(d);
  return all;
}

static std::string serverSources()
{
  std::string root = HERALD_SOURCE_DIR;
  std::string all;
  for (const char* d : {"win/winvnc", "win/rfb_win32", "common/rfb",
                        "common/network", "common/core"})
    all += slurpDir(root + "/" + d);
  return all;
}

// Whether "name" is the first argument of a constructor somewhere
static bool isDefined(const std::string& src, const std::string& name)
{
  std::string quoted = "\"" + name + "\"";
  size_t at = 0;
  while ((at = src.find(quoted, at)) != std::string::npos) {
    size_t after = at + quoted.size();
    while (after < src.size() && (src[after] == ' ' || src[after] == '\n'))
      after++;
    size_t before = at;
    while (before > 0 && (src[before - 1] == ' ' || src[before - 1] == '\n'))
      before--;
    if (after < src.size() && src[after] == ',' && before > 0 &&
        src[before - 1] == '(')
      return true;
    at = after;
  }
  return false;
}

TEST(SetupKeys, everySettingIsOneTheServerReads)
{
  std::string src = serverSources();
  ASSERT_GT(src.size(), 100000u) << "found no sources at " HERALD_SOURCE_DIR;
  // The check itself works: a known one and an invented one
  ASSERT_TRUE(isDefined(src, "ShowBanner"));
  ASSERT_FALSE(isDefined(src, "NoSuchSettingAtAll"));

  for (const herald::setup::KeyInfo* k :
       herald::setup::keys(herald::setup::Section::Settings))
    EXPECT_TRUE(isDefined(src, k->name))
      << k->name << " is not defined as a setting in the server's sources";
  for (const herald::setup::KeyInfo* k :
       herald::setup::keys(herald::setup::Section::Policy))
    EXPECT_TRUE(isDefined(src, k->name)) << k->name;
  // Install's Port is the server's PortNumber
  EXPECT_TRUE(isDefined(src, "PortNumber"));
}
