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

#include <winsock2.h>
#include <windows.h>
#include <shlobj.h>

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <rfb/PasswordHash.h>

#include "WinSetup.h"

using namespace herald::setup;

namespace hvsetup {

// ---- output --------------------------------------------------------------------

// The program has no console of its own: say it on its parent's, or into
// the pipe or file it was started with
static void say(const std::string& text, bool error = false)
{
  static bool attached = false;
  if (!attached) {
    AttachConsole(ATTACH_PARENT_PROCESS);
    attached = true;
  }
  HANDLE h = GetStdHandle(error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
  if (h == nullptr || h == INVALID_HANDLE_VALUE)
    return;
  DWORD n;
  std::string line = text + "\r\n";
  WriteFile(h, line.data(), (DWORD)line.size(), &n, nullptr);
}

static std::string dataDir()
{
  char path[MAX_PATH];
  if (SHGetFolderPathA(nullptr, CSIDL_COMMON_APPDATA, nullptr, 0, path) != S_OK)
    return "";
  return std::string(path) + "\\HeraldVNC";
}

// What was done, for whoever has to find out later. Never a password.
static void logLines(const std::string& file, const std::vector<std::string>& lines)
{
  if (file.empty())
    return;
  CreateDirectoryA(dataDir().c_str(), nullptr);
  HANDLE h = CreateFileA(file.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ,
                         nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE)
    return;
  SYSTEMTIME t;
  GetLocalTime(&t);
  char stamp[32];
  snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d ", t.wYear,
           t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
  for (const std::string& l : lines) {
    std::string s = stamp + l + "\r\n";
    DWORD n;
    WriteFile(h, s.data(), (DWORD)s.size(), &n, nullptr);
  }
  CloseHandle(h);
}

static bool readFile(const std::string& path, std::string* out)
{
  HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE)
    return false;
  char buf[4096];
  DWORD n;
  out->clear();
  // An ini is small: a megabyte is not one
  while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n) {
    out->append(buf, n);
    if (out->size() > (1u << 20)) {
      CloseHandle(h);
      return false;
    }
  }
  CloseHandle(h);
  return true;
}

// ---- what is there now ---------------------------------------------------------

Layer readSettings(Store& store, Hive hive)
{
  Layer l;
  for (const KeyInfo* k : keys(Section::Settings)) {
    Value v;
    if (!store.get(hive, SettingsKey, k->name, &v))
      continue;
    if (v.kind == Value::Dword)
      l.settings[k->name] = std::to_string(v.dword);
    else if (v.kind == Value::String)
      l.settings[k->name] = v.str;
  }
  Value port;
  if (store.get(hive, SettingsKey, "PortNumber", &port) &&
      port.kind == Value::Dword)
    l.install["Port"] = std::to_string(port.dword);
  return l;
}

// ---- the commands -----------------------------------------------------------------

static std::string lowerOf(std::string s)
{
  for (char& c : s)
    c = (char)tolower((unsigned char)c);
  return s;
}

static int printProblems(const std::vector<Problem>& problems,
                         const std::string& logFile)
{
  std::vector<std::string> lines;
  int code = problems.empty() ? Ok : problems[0].code;
  for (const Problem& p : problems) {
    say("heraldvnc-config: " + p.message, true);
    lines.push_back("error " + std::to_string(p.code) + ": " + p.message);
  }
  logLines(logFile, lines);
  return code;
}

static int apply_(const std::vector<std::string>& rest)
{
  // Our own switches first; the rest are the settings'
  std::vector<std::string> args;
  Part part = Part::Both;
  std::string logFile = dataDir().empty() ? "" : dataDir() + "\\install.log";
  std::string serverExe;
  for (const std::string& a : rest) {
    std::string l = lowerOf(a);
    if (l.compare(0, 6, "/part=") == 0) {
      std::string v = l.substr(6);
      if (v == "machine") part = Part::Machine;
      else if (v == "user") part = Part::User;
      else if (v == "both") part = Part::Both;
      else {
        say("heraldvnc-config: /Part= must be machine, user or both", true);
        return UsageError;
      }
    } else if (l.compare(0, 11, "/enginelog=") == 0) {
      logFile = a.substr(11);
    } else if (l.compare(0, 11, "/serverexe=") == 0) {
      serverExe = a.substr(11);
    } else {
      args.push_back(a);
    }
  }

  Inputs in;
  std::string config;
  std::vector<Problem> problems;
  parseArguments(args, &in.arguments, &config, &problems);

  if (!config.empty()) {
    std::string text;
    if (!readFile(config, &text)) {
      Problem p;
      p.code = IniUnreadable;
      p.message = "cannot read " + config;
      problems.push_back(p);
    } else {
      parseIni(text, &in.ini, &problems);
    }
  }
  if (!problems.empty())
    return printProblems(problems, logFile);

  RegistryStore store;
  in.existing = readSettings(store, Hive::Machine);
  in.upgrade = !in.existing.settings.empty();

  Plan plan;
  if (!resolve(in, &plan, &problems))
    return printProblems(problems, logFile);

  WinEnvironment env;
  Options opt;
  opt.part = part;
  opt.serverExe = serverExe;
  Result r = apply(plan, store, env, opt);

  std::vector<std::string> lines = r.log;
  lines.push_back("profile " + std::string(profileName(plan.profile)) +
                  (plan.profileApplied ? " applied" : " not applied (upgrade)"));
  for (const std::string& w : plan.warnings)
    lines.push_back("warning: " + w);
  for (const std::string& w : r.warnings)
    lines.push_back("warning: " + w);
  if (r.code != Ok)
    lines.push_back("error " + std::to_string(r.code) + ": " + r.message);
  else
    lines.push_back("done");
  logLines(logFile, lines);
  for (const std::string& w : plan.warnings)
    say("heraldvnc-config: warning: " + w);
  for (const std::string& w : r.warnings)
    say("heraldvnc-config: warning: " + w);
  if (r.code != Ok)
    say("heraldvnc-config: " + r.message, true);
  return r.code;
}

static int export_(const std::vector<std::string>& rest)
{
  Hive hive = Hive::Machine;
  std::string file;
  for (const std::string& a : rest) {
    if (strcasecmp(a.c_str(), "-user") == 0)
      hive = Hive::User;
    else
      file = a;
  }
  RegistryStore store;
  Layer l = readSettings(store, hive);
  std::string text = exportIni(l);
  if (file.empty()) {
    say(text);
    return Ok;
  }
  WinEnvironment env;
  if (!env.writeFile(file, text)) {
    say("heraldvnc-config: cannot write " + file, true);
    return WriteFailed;
  }
  return Ok;
}

// A line from standard input. At a console the typing isn't shown.
static bool readLine(HANDLE in, const char* prompt, std::string* out)
{
  DWORD mode = 0;
  bool console = GetConsoleMode(in, &mode) != 0;
  if (console) {
    say(prompt);
    SetConsoleMode(in, mode & ~ENABLE_ECHO_INPUT);
  }
  out->clear();
  char c;
  DWORD n;
  bool got = false;
  while (ReadFile(in, &c, 1, &n, nullptr) && n == 1) {
    got = true;
    if (c == '\n')
      break;
    if (c != '\r')
      *out += c;
    if (out->size() > rfb::MaxHeraldPasswordLength + 1)
      break;
  }
  if (console)
    SetConsoleMode(in, mode);
  return got || !out->empty();
}

static int hash_()
{
  // The password comes on standard input or is typed, never on the command
  // line, where every program can see it
  HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
  std::string pw;
  if (in != nullptr && in != INVALID_HANDLE_VALUE) {
    DWORD mode;
    bool console = GetConsoleMode(in, &mode) != 0;
    readLine(in, "Password: ", &pw);
    if (console) {
      std::string again;
      readLine(in, "Again: ", &again);
      if (again != pw) {
        say("heraldvnc-config: the two passwords differ", true);
        return PasswordProblem;
      }
    }
  }
  if (pw.size() < 8 || pw.size() > rfb::MaxHeraldPasswordLength) {
    say("heraldvnc-config: the password must be 8 to 255 characters",
        true);
    return PasswordProblem;
  }
  try {
    say(rfb::makePasswordHash(pw.c_str()));
  } catch (std::exception& e) {
    say(std::string("heraldvnc-config: ") + e.what(), true);
    return PasswordProblem;
  }
  return Ok;
}

bool runSetupCommand(int argc, char** argv, int* exitCode)
{
  if (argc < 2)
    return false;
  std::vector<std::string> rest;
  for (int i = 2; i < argc; i++)
    rest.push_back(argv[i]);
  if (strcasecmp(argv[1], "-apply") == 0) {
    *exitCode = apply_(rest);
    return true;
  }
  if (strcasecmp(argv[1], "-export") == 0) {
    *exitCode = export_(rest);
    return true;
  }
  if (strcasecmp(argv[1], "-hash") == 0) {
    *exitCode = hash_();
    return true;
  }
  return false;
}

}
