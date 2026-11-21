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
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <aclapi.h>
#include <sddl.h>

#include <stdio.h>

#include <rdr/RandomStream.h>

#include "WinSetup.h"

using namespace herald::setup;

namespace hvsetup {

static HKEY rootOf(Hive h)
{
  return h == Hive::Machine ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
}

// The 64-bit view: the server is a 64-bit program, and so is the policy
static const REGSAM View = KEY_WOW64_64KEY;

bool RegistryStore::get(Hive hive, const std::string& key,
                        const std::string& name, Value* out)
{
  HKEY k;
  if (RegOpenKeyExA(rootOf(hive), key.c_str(), 0, KEY_QUERY_VALUE | View,
                    &k) != ERROR_SUCCESS)
    return false;
  DWORD type = 0, size = 0;
  LONG r = RegQueryValueExA(k, name.c_str(), nullptr, &type, nullptr, &size);
  std::vector<BYTE> data;
  if (r == ERROR_SUCCESS) {
    data.resize(size + 1);
    r = RegQueryValueExA(k, name.c_str(), nullptr, &type, data.data(), &size);
    data.resize(size);
  }
  RegCloseKey(k);
  if (r != ERROR_SUCCESS)
    return false;

  if (type == REG_DWORD && size == 4) {
    DWORD d;
    memcpy(&d, data.data(), 4);
    *out = Value::ofDword(d);
  } else if (type == REG_BINARY) {
    *out = Value::ofBinary(std::vector<uint8_t>(data.begin(), data.end()));
  } else {
    std::string s((const char*)data.data(), data.size());
    while (!s.empty() && s.back() == '\0')
      s.pop_back();
    *out = Value::ofString(s);
  }
  return true;
}

bool RegistryStore::set(Hive hive, const std::string& key,
                        const std::string& name, const Value& v)
{
  HKEY k;
  if (RegCreateKeyExA(rootOf(hive), key.c_str(), 0, nullptr, 0,
                      KEY_SET_VALUE | View, nullptr, &k,
                      nullptr) != ERROR_SUCCESS)
    return false;
  LONG r;
  switch (v.kind) {
  case Value::Dword:
    r = RegSetValueExA(k, name.c_str(), 0, REG_DWORD,
                       (const BYTE*)&v.dword, 4);
    break;
  case Value::Binary:
    r = RegSetValueExA(k, name.c_str(), 0, REG_BINARY, v.bin.data(),
                       (DWORD)v.bin.size());
    break;
  default:
    r = RegSetValueExA(k, name.c_str(), 0, REG_SZ,
                       (const BYTE*)v.str.c_str(), (DWORD)v.str.size() + 1);
    break;
  }
  RegCloseKey(k);
  return r == ERROR_SUCCESS;
}

bool RegistryStore::remove(Hive hive, const std::string& key,
                           const std::string& name)
{
  HKEY k;
  LONG r = RegOpenKeyExA(rootOf(hive), key.c_str(), 0, KEY_SET_VALUE | View,
                         &k);
  if (r == ERROR_FILE_NOT_FOUND)
    return true;
  if (r != ERROR_SUCCESS)
    return false;
  r = RegDeleteValueA(k, name.c_str());
  RegCloseKey(k);
  return r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND;
}

bool RegistryStore::protect(Hive hive, const std::string& key)
{
  HKEY k;
  if (RegCreateKeyExA(rootOf(hive), key.c_str(), 0, nullptr, 0,
                      READ_CONTROL | WRITE_DAC | View, nullptr, &k,
                      nullptr) != ERROR_SUCCESS)
    return false;
  // Administrators and the system, for the key and what is under it; no
  // inheriting from above (Users may read HKLM\Software)
  PSECURITY_DESCRIPTOR sd = nullptr;
  bool ok = false;
  if (ConvertStringSecurityDescriptorToSecurityDescriptorA(
        "D:PAI(A;OICI;KA;;;BA)(A;OICI;KA;;;SY)", SDDL_REVISION_1, &sd,
        nullptr)) {
    PACL dacl = nullptr;
    BOOL present = FALSE, defaulted = FALSE;
    if (GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) &&
        present) {
      ok = SetSecurityInfo(k, SE_REGISTRY_KEY,
                           DACL_SECURITY_INFORMATION |
                           PROTECTED_DACL_SECURITY_INFORMATION,
                           nullptr, nullptr, dacl, nullptr) == ERROR_SUCCESS;
    }
    LocalFree(sd);
  }
  RegCloseKey(k);
  return ok;
}

// ---- the machine ------------------------------------------------------------

std::string WinEnvironment::hostName()
{
  char name[256];
  DWORD n = sizeof(name);
  if (GetComputerNameExA(ComputerNameDnsHostname, name, &n))
    return name;
  return "unknown-host";
}

std::vector<std::string> WinEnvironment::addresses()
{
  std::vector<std::string> out;
  ULONG size = 16 * 1024;
  std::vector<BYTE> buf(size);
  ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                GAA_FLAG_SKIP_DNS_SERVER;
  ULONG r = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                 (PIP_ADAPTER_ADDRESSES)buf.data(), &size);
  if (r == ERROR_BUFFER_OVERFLOW) {
    buf.resize(size);
    r = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                             (PIP_ADAPTER_ADDRESSES)buf.data(), &size);
  }
  if (r != NO_ERROR)
    return out;

  for (PIP_ADAPTER_ADDRESSES a = (PIP_ADAPTER_ADDRESSES)buf.data(); a;
       a = a->Next) {
    if (a->OperStatus != IfOperStatusUp ||
        a->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
      continue;
    for (PIP_ADAPTER_UNICAST_ADDRESS u = a->FirstUnicastAddress; u;
         u = u->Next) {
      char text[INET6_ADDRSTRLEN];
      const sockaddr* sa = u->Address.lpSockaddr;
      if (sa->sa_family == AF_INET) {
        const in_addr* ia = &((const sockaddr_in*)sa)->sin_addr;
        if (!InetNtopA(AF_INET, (void*)ia, text, sizeof(text)))
          continue;
        // Not the self-assigned ones
        if (strncmp(text, "169.254.", 8) == 0 || strncmp(text, "127.", 4) == 0)
          continue;
      } else if (sa->sa_family == AF_INET6) {
        const in6_addr* ia = &((const sockaddr_in6*)sa)->sin6_addr;
        if (IN6_IS_ADDR_LINKLOCAL(ia) || IN6_IS_ADDR_LOOPBACK(ia))
          continue;
        if (!InetNtopA(AF_INET6, (void*)ia, text, sizeof(text)))
          continue;
      } else {
        continue;
      }
      out.push_back(text);
    }
  }
  return out;
}

std::string WinEnvironment::now()
{
  SYSTEMTIME t;
  GetLocalTime(&t);
  char buf[32];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d", t.wYear,
           t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
  return buf;
}

bool WinEnvironment::randomBytes(uint8_t* out, size_t n)
{
  rdr::RandomStream rs;
  if (!rs.hasData(n))
    return false;
  rs.readBytes(out, n);
  return true;
}

bool WinEnvironment::directoryExists(const std::string& path)
{
  DWORD a = GetFileAttributesA(path.c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool WinEnvironment::directoryIsOpen(const std::string& path)
{
  PACL dacl = nullptr;
  PSECURITY_DESCRIPTOR sd = nullptr;
  if (GetNamedSecurityInfoA(path.c_str(), SE_FILE_OBJECT,
                            DACL_SECURITY_INFORMATION, nullptr, nullptr,
                            &dacl, nullptr, &sd) != ERROR_SUCCESS)
    return false;
  bool open = false;
  if (dacl) {
    // Everyone, Users, Authenticated Users
    const char* sids[] = {"S-1-1-0", "S-1-5-32-545", "S-1-5-11"};
    for (const char* text : sids) {
      PSID sid = nullptr;
      if (!ConvertStringSidToSidA(text, &sid))
        continue;
      for (DWORD i = 0; i < dacl->AceCount && !open; i++) {
        void* ace = nullptr;
        if (!GetAce(dacl, i, &ace))
          continue;
        ACE_HEADER* h = (ACE_HEADER*)ace;
        if (h->AceType != ACCESS_ALLOWED_ACE_TYPE)
          continue;
        ACCESS_ALLOWED_ACE* a = (ACCESS_ALLOWED_ACE*)ace;
        if (EqualSid((PSID)&a->SidStart, sid) &&
            (a->Mask & (FILE_LIST_DIRECTORY | FILE_READ_DATA | GENERIC_READ |
                        GENERIC_ALL | FILE_ALL_ACCESS)))
          open = true;
      }
      LocalFree(sid);
    }
  }
  LocalFree(sd);
  return open;
}

bool WinEnvironment::writeFile(const std::string& path,
                               const std::string& text)
{
  // Whole or not at all: a temporary file, then a rename over the name
  std::string tmp = path + ".tmp";
  HANDLE h = CreateFileA(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE)
    return false;
  DWORD written = 0;
  bool ok = WriteFile(h, text.data(), (DWORD)text.size(), &written, nullptr) &&
            written == text.size() && FlushFileBuffers(h);
  CloseHandle(h);
  if (!ok || !MoveFileExA(tmp.c_str(), path.c_str(),
                          MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileA(tmp.c_str());
    return false;
  }
  return true;
}

bool WinEnvironment::removeFile(const std::string& path)
{
  return DeleteFileA(path.c_str()) != 0;
}

// netsh, from the system folder, waiting for it. Nothing but our own
// strings goes into the command line (the rule name, a port number, the
// addresses the setup already checked, the program's path).
static bool runNetsh(const std::string& args, bool mustSucceed)
{
  char sys[MAX_PATH];
  if (!GetSystemDirectoryA(sys, sizeof(sys)))
    return false;
  std::string exe = std::string(sys) + "\\netsh.exe";
  std::string cmd = "\"" + exe + "\" " + args;
  STARTUPINFOA si;
  ZeroMemory(&si, sizeof(si));
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESHOWWINDOW;
  si.wShowWindow = SW_HIDE;
  PROCESS_INFORMATION pi;
  std::vector<char> buf(cmd.begin(), cmd.end());
  buf.push_back(0);
  if (!CreateProcessA(exe.c_str(), buf.data(), nullptr, nullptr, FALSE,
                      CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    return false;
  WaitForSingleObject(pi.hProcess, 30000);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return mustSucceed ? code == 0 : true;
}

bool WinEnvironment::removeFirewallRule(const std::string& name)
{
  // No such rule is not a failure
  return runNetsh("advfirewall firewall delete rule name=\"" + name + "\"",
                  false);
}

bool WinEnvironment::setFirewallRule(const std::string& name,
                                     const std::string& port,
                                     const std::string& remote,
                                     const std::string& program,
                                     const std::string& profiles)
{
  // Only what can be in a port and an address list
  if (port.find_first_not_of("0123456789") != std::string::npos ||
      remote.find_first_not_of("0123456789abcdefABCDEF:./,[]LocalSubnetAny")
        != std::string::npos ||
      program.find('"') != std::string::npos ||
      profiles.find_first_not_of("anydomprivtel,") != std::string::npos)
    return false;
  std::string r;
  for (char c : remote)
    if (c != '[' && c != ']')
      r += c;
  removeFirewallRule(name);
  std::string args = "advfirewall firewall add rule name=\"" + name +
                     "\" dir=in action=allow protocol=TCP localport=" + port +
                     " remoteip=" + r + " profile=" + profiles + " enable=yes";
  if (!program.empty())
    args += " program=\"" + program + "\"";
  return runNetsh(args, true);
}

}
