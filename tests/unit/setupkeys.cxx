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

// The default each setting is given here is the one the server's own definition has:
// the text after ("Name", up to the closing ");", without its strings, holds the
// default as its first true, false or number.
static std::string withoutStrings(const std::string& in)
{
  std::string out;
  bool inStr = false;
  for (size_t i = 0; i < in.size(); i++) {
    char c = in[i];
    if (inStr) {
      if (c == '\\') i++;
      else if (c == '"') inStr = false;
    } else if (c == '"') {
      inStr = true;
    } else {
      out += c;
    }
  }
  return out;
}

static std::string serverDefault(const std::string& src, const std::string& name)
{
  std::string quoted = "\"" + name + "\"";
  size_t at = 0;
  while ((at = src.find(quoted, at)) != std::string::npos) {
    size_t before = at;
    while (before > 0 && (src[before - 1] == ' ' || src[before - 1] == '\n')) before--;
    size_t after = at + quoted.size();
    while (after < src.size() && (src[after] == ' ' || src[after] == '\n')) after++;
    if (before > 0 && src[before - 1] == '(' && after < src.size() && src[after] == ',') {
      size_t end = src.find(");", after);
      std::string body = withoutStrings(src.substr(after + 1, end - after - 1));
      // the first true, false or integer
      size_t i = 0;
      while (i < body.size()) {
        if (body.compare(i, 4, "true") == 0) return "1";
        if (body.compare(i, 5, "false") == 0) return "0";
        if (isdigit((unsigned char)body[i])) {
          size_t j = i;
          while (j < body.size() && isdigit((unsigned char)body[j])) j++;
          return body.substr(i, j - i);
        }
        i++;
      }
      return "";
    }
    at = after;
  }
  return "?";
}

TEST(SetupKeys, theDefaultsAreTheServers)
{
  std::string src = serverSources();
  ASSERT_GT(src.size(), 100000u);
  // the check itself: a known flag and a known number
  ASSERT_EQ(serverDefault(src, "AcceptKeyEvents"), "1");
  ASSERT_EQ(serverDefault(src, "AllowSeconds"), "10");

  for (const auto& kv : herald::setup::defaultSettings()) {
    // the access mode and the choices are text: not read from the source
    const herald::setup::KeyInfo* k = herald::setup::findKey(herald::setup::Section::Settings, kv.first);
    if (k->type == herald::setup::Type::Choice || k->type == herald::setup::Type::List ||
        k->type == herald::setup::Type::Text)
      continue;
    EXPECT_EQ(serverDefault(src, kv.first), kv.second) << kv.first;
  }
}
