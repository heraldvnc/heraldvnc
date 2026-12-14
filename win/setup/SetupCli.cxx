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

#include <winsock2.h>
// Before iphlpapi.h: MSVC's declares the IPv6 TCP table only with it
#include <ws2tcpip.h>
#include <windows.h>
#include <shlobj.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <aclapi.h>

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <set>
#include <vector>

#include <rfb/PasswordHash.h>

#include <winvnc/InstallCheck.h>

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

// ---- the install folder ----------------------------------------------------------

static bool pathExists(const std::string& p)
{
  return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::string parentOf(const std::string& p)
{
  size_t at = p.find_last_of("\\/");
  if (at == std::string::npos || at == 0)
    return p;
  // C:\ is its own parent
  if (at == 2 && p[1] == ':')
    return p.substr(0, 3);
  return p.substr(0, at);
}

static bool securityOf(const std::string& path, PSECURITY_DESCRIPTOR* sd)
{
  return GetNamedSecurityInfoA(path.c_str(), SE_FILE_OBJECT,
                               OWNER_SECURITY_INFORMATION |
                               DACL_SECURITY_INFORMATION, nullptr, nullptr,
                               nullptr, nullptr, sd) == ERROR_SUCCESS;
}

// Whether HeraldVNC may be installed in dir (D46: the service runs the
// program in it as SYSTEM, so only administrators may be able to change
// the folder, or one above it). A folder that doesn't exist yet takes the
// permissions of the nearest one that does.
static bool installFolderIsSafe(const std::string& dir, std::string* why)
{
  std::string cur = dir;
  while (!cur.empty() && (cur.back() == '\\' || cur.back() == '/') &&
         cur.size() > 3)
    cur.pop_back();
  while (!pathExists(cur)) {
    std::string up = parentOf(cur);
    if (up == cur) {
      *why = "the folder " + dir + " can't be checked";
      return false;
    }
    cur = up;
  }
  bool first = true;
  for (;;) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!securityOf(cur, &sd)) {
      *why = "the permissions of " + cur + " can't be read";
      return false;
    }
    std::string who;
    bool ok = winvnc::install::onlyAdminsCanChange(
      sd, first ? winvnc::install::Kind::Folder
                : winvnc::install::Kind::Ancestor, &who);
    LocalFree(sd);
    if (!ok) {
      *why = "the folder " + cur + " can be changed by " + who +
             ": the service runs the program in it as SYSTEM, so install "
             "somewhere only administrators can write, such as Program "
             "Files";
      return false;
    }
    std::string up = parentOf(cur);
    if (up == cur)
      return true;
    cur = up;
    first = false;
  }
}

// ---- the service is up -------------------------------------------------------------

static const char* ServiceName = "HeraldVNC";

// The process id of the running service, or 0 (and why)
static DWORD servicePid(std::string* state)
{
  SC_HANDLE scm = OpenSCManagerA(nullptr, nullptr, SC_MANAGER_CONNECT);
  if (!scm) {
    *state = "can't reach the service manager";
    return 0;
  }
  SC_HANDLE svc = OpenServiceA(scm, ServiceName, SERVICE_QUERY_STATUS);
  DWORD pid = 0;
  if (!svc) {
    *state = "the HeraldVNC service is not installed";
  } else {
    SERVICE_STATUS_PROCESS st;
    DWORD n;
    if (QueryServiceStatusEx(svc, SC_STATUS_PROCESS_INFO, (LPBYTE)&st,
                             sizeof(st), &n)) {
      if (st.dwCurrentState == SERVICE_RUNNING)
        pid = st.dwProcessId;
      else
        *state = "the HeraldVNC service is not running (state " +
                 std::to_string(st.dwCurrentState) + ")";
    } else {
      *state = "the service's state can't be read";
    }
    CloseServiceHandle(svc);
  }
  CloseServiceHandle(scm);
  return pid;
}

// The service process and the programs it started: the service itself only
// starts the server (and its agent) in the user's session, and that is
// what listens
static std::set<DWORD> serviceFamily(DWORD pid)
{
  std::set<DWORD> family;
  family.insert(pid);
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE)
    return family;
  PROCESSENTRY32 e;
  e.dwSize = sizeof(e);
  // Children come after their parent only by luck: go round until nothing new
  bool grew = true;
  while (grew) {
    grew = false;
    if (Process32First(snap, &e)) {
      do {
        if (family.count(e.th32ParentProcessID) && !family.count(e.th32ProcessID)) {
          family.insert(e.th32ProcessID);
          grew = true;
        }
      } while (Process32Next(snap, &e));
    }
  }
  CloseHandle(snap);
  return family;
}

// Whether one of pids (none: any process) is listening on the TCP port
static bool listening(unsigned port, const std::set<DWORD>& pids)
{
  for (ULONG family : {(ULONG)AF_INET, (ULONG)AF_INET6}) {
    ULONG size = 0;
    GetExtendedTcpTable(nullptr, &size, FALSE, family,
                        TCP_TABLE_OWNER_PID_LISTENER, 0);
    std::vector<BYTE> buf(size + 1024);
    size = (ULONG)buf.size();
    if (GetExtendedTcpTable(buf.data(), &size, FALSE, family,
                            TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR)
      continue;
    if (family == AF_INET) {
      MIB_TCPTABLE_OWNER_PID* t = (MIB_TCPTABLE_OWNER_PID*)buf.data();
      for (DWORD i = 0; i < t->dwNumEntries; i++)
        if (ntohs((u_short)t->table[i].dwLocalPort) == port &&
            (pids.empty() || pids.count(t->table[i].dwOwningPid)))
          return true;
    } else {
      MIB_TCP6TABLE_OWNER_PID* t = (MIB_TCP6TABLE_OWNER_PID*)buf.data();
      for (DWORD i = 0; i < t->dwNumEntries; i++)
        if (ntohs((u_short)t->table[i].dwLocalPort) == port &&
            (pids.empty() || pids.count(t->table[i].dwOwningPid)))
          return true;
    }
  }
  return false;
}

// The service is running and has the port open: not by connecting, which
// the Hosts filter may refuse from this very computer
static int probe_(const std::vector<std::string>& rest)
{
  unsigned port = 0;
  bool user = false;
  int seconds = 20;
  for (const std::string& a : rest) {
    std::string l = lowerOf(a);
    if (l.compare(0, 6, "/port=") == 0)
      port = (unsigned)strtoul(a.c_str() + 6, nullptr, 10);
    else if (l.compare(0, 9, "/seconds=") == 0)
      seconds = atoi(a.c_str() + 9);
    else if (l == "-user" || l == "/mode=user")
      user = true;
  }
  if (!port) {
    // The port the settings have
    RegistryStore store;
    Value v;
    port = (store.get(user ? Hive::User : Hive::Machine, SettingsKey,
                      "PortNumber", &v) && v.kind == Value::Dword)
             ? v.dword : 5900;
  }
  std::string state = "";
  for (int i = 0; i <= seconds * 2; i++) {
    DWORD pid = 0;
    bool ok;
    if (user) {
      ok = listening(port, std::set<DWORD>());
      state = "nothing is listening on TCP port " + std::to_string(port);
    } else {
      pid = servicePid(&state);
      ok = pid != 0 && listening(port, serviceFamily(pid));
      if (pid != 0 && !ok)
        state = "the service is running but is not listening on TCP port " +
                std::to_string(port);
    }
    if (ok) {
      say("HeraldVNC is running and listening on TCP port " +
          std::to_string(port));
      return Ok;
    }
    Sleep(500);
  }
  say("heraldvnc-config: " + state + " (see the Application event log, "
      "source HeraldVNC)", true);
  return NotListening;
}

static int apply_(const std::vector<std::string>& rest, bool checkOnly)
{
  // Our own switches first; the rest are the settings'
  std::vector<std::string> args;
  Part part = Part::Both;
  std::string logFile = dataDir().empty() ? "" : dataDir() + "\\install.log";
  std::string serverExe, installDir, resultFile, wizardFile;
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
    } else if (l.compare(0, 12, "/installdir=") == 0) {
      installDir = a.substr(12);
    } else if (l.compare(0, 12, "/resultfile=") == 0) {
      resultFile = a.substr(12);
    } else if (l.compare(0, 8, "/wizard=") == 0) {
      wizardFile = a.substr(8);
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
  // What the wizard asked, under everything that was given: it only asks
  // about what the ini and the arguments leave open
  if (!wizardFile.empty()) {
    std::string text;
    Layer wiz;
    if (!readFile(wizardFile, &text)) {
      Problem p;
      p.code = IniUnreadable;
      p.message = "cannot read the wizard's answers";
      problems.push_back(p);
    } else if (parseIni(text, &wiz, &problems)) {
      // The answers sit under the arguments and the ini
      for (const auto& kv : wiz.install)
        if (!in.ini.install.count(kv.first) &&
            !in.arguments.install.count(kv.first))
          in.ini.install[kv.first] = kv.second;
      for (const auto& kv : wiz.settings)
        if (!in.ini.settings.count(kv.first) &&
            !in.arguments.settings.count(kv.first))
          in.ini.settings[kv.first] = kv.second;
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

  // The folder, whatever else: this is what the service will run as SYSTEM
  std::string why;
  if (!installDir.empty() && !installFolderIsSafe(installDir, &why)) {
    Problem p;
    p.code = UnsafeFolder;
    p.message = why;
    problems.push_back(p);
    return printProblems(problems, logFile);
  }

  if (checkOnly) {
    for (const std::string& w : plan.warnings)
      say("heraldvnc-config: warning: " + w);
    say("heraldvnc-config: the settings are valid");
    return Ok;
  }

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
  // For the installer, which can't see the ini: how it was set up
  if (!resultFile.empty() && r.code == Ok) {
    std::string mode = plan.install.count("Mode")
                         ? lowerOf(plan.install.at("Mode")) : "";
    if (mode.empty()) {
      std::string st;
      SC_HANDLE scm = OpenSCManagerA(nullptr, nullptr, SC_MANAGER_CONNECT);
      SC_HANDLE svc = scm ? OpenServiceA(scm, ServiceName, SERVICE_QUERY_STATUS)
                          : nullptr;
      mode = svc ? "service" : "user";
      if (svc) CloseServiceHandle(svc);
      if (scm) CloseServiceHandle(scm);
    }
    std::string addrs;
    for (const std::string& a : env.addresses())
      addrs += (addrs.empty() ? "" : ";") + a;
    std::string port = plan.install.count("Port") ? plan.install.at("Port")
                                                  : "5900";
    env.writeFile(resultFile, "mode=" + mode + "\r\nrecord=" + r.recordFile +
                              "\r\nport=" + port + "\r\naddresses=" + addrs +
                              "\r\nhost=" + env.hostName() + "\r\n");
  }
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

// The IPv4 networks this PC is on now, as 192.168.1.0/24, one per line: the
// "local network" the firewall rule allows, for the wizard to show
static std::string localNetworks()
{
  ULONG size = 16 * 1024;
  std::vector<char> buf(size);
  ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                GAA_FLAG_SKIP_DNS_SERVER;
  ULONG rc = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                  (IP_ADAPTER_ADDRESSES*)buf.data(), &size);
  if (rc == ERROR_BUFFER_OVERFLOW) {
    buf.resize(size);
    rc = GetAdaptersAddresses(AF_INET, flags, nullptr,
                              (IP_ADAPTER_ADDRESSES*)buf.data(), &size);
  }
  if (rc != NO_ERROR)
    return "";
  std::set<std::string> seen;
  std::string text;
  for (IP_ADAPTER_ADDRESSES* a = (IP_ADAPTER_ADDRESSES*)buf.data(); a;
       a = a->Next) {
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
      continue;
    for (IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u;
         u = u->Next) {
      if (u->Address.lpSockaddr->sa_family != AF_INET)
        continue;
      unsigned long ip = ntohl(((sockaddr_in*)u->Address.lpSockaddr)->sin_addr.s_addr);
      unsigned bits = u->OnLinkPrefixLength;
      if (bits == 0 || bits > 32 || (ip >> 24) == 127 ||
          (ip >> 16) == 0xA9FE)       // loopback, link-local
        continue;
      unsigned long mask = bits == 32 ? 0xFFFFFFFFul
                                      : (0xFFFFFFFFul << (32 - bits)) & 0xFFFFFFFFul;
      unsigned long net = ip & mask;
      char one[40];
      snprintf(one, sizeof(one), "%lu.%lu.%lu.%lu/%u", (net >> 24) & 255,
               (net >> 16) & 255, (net >> 8) & 255, net & 255, bits);
      if (seen.insert(one).second)
        text += std::string(one) + "\r\n";
    }
  }
  return text;
}

bool runSetupCommand(int argc, char** argv, int* exitCode)
{
  if (argc < 2)
    return false;
  std::vector<std::string> rest;
  for (int i = 2; i < argc; i++)
    rest.push_back(argv[i]);
  if (strcasecmp(argv[1], "-apply") == 0) {
    *exitCode = apply_(rest, false);
    return true;
  }
  if (strcasecmp(argv[1], "-check") == 0) {
    // Everything -apply checks, and nothing changed: the installer asks
    // before it copies a file
    *exitCode = apply_(rest, true);
    return true;
  }
  if (strcasecmp(argv[1], "-defaults") == 0) {
    // The settings a setup with this profile and use ends up with, one
    // Name=value per line: the wizard's Advanced page starts from them
    Profile p = Profile::Standard;
    std::string use = "Both";
    for (const std::string& a : rest) {
      std::string l = lowerOf(a);
      if (l.compare(0, 9, "/profile=") == 0)
        parseProfile(a.substr(9), &p);
      else if (l.compare(0, 5, "/use=") == 0)
        use = a.substr(5);
    }
    std::string text;
    for (const auto& kv : effectiveSettings(p, use))
      text += kv.first + "=" + kv.second + "\r\n";
    say(text);
    *exitCode = Ok;
    return true;
  }
  if (strcasecmp(argv[1], "-networks") == 0) {
    say(localNetworks());
    *exitCode = Ok;
    return true;
  }
  if (strcasecmp(argv[1], "-given") == 0) {
    // Which install options the ini and the arguments already give: the
    // installer's wizard doesn't ask about those
    Layer l;
    std::string config, text;
    std::vector<Problem> problems;
    parseArguments(rest, &l, &config, &problems);
    if (!config.empty() && readFile(config, &text))
      parseIni(text, &l, &problems);
    std::string keysOut;
    for (const auto& kv : l.install)
      keysOut += (keysOut.empty() ? "" : ",") + kv.first;
    say("given=" + keysOut);
    *exitCode = Ok;
    return true;
  }
  if (strcasecmp(argv[1], "-probe") == 0) {
    *exitCode = probe_(rest);
    return true;
  }
  if (strcasecmp(argv[1], "-remove") == 0) {
    // What the installer made outside the registry, for the uninstaller
    WinEnvironment env;
    *exitCode = env.removeFirewallRule(FirewallRuleName) ? Ok : ServiceFailed;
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
