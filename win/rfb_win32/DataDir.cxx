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

// -=- DataDir.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <windows.h>
#include <shlobj.h>
#include <aclapi.h>
#include <sddl.h>

#include <rfb_win32/DataDir.h>

using namespace rfb::win32;

// SYSTEM and Administrators: full control. Users: read and execute.
// Inherited by everything created inside.
static const char* dataDirSDDL =
  "D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1200a9;;;BU)";
// SYSTEM and Administrators only, for what may hold secrets (crash dumps
// hold whatever was in memory)
static const char* adminsDirSDDL =
  "D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)";

bool rfb::win32::isLocalSystem()
{
  HANDLE token;
  union {
    TOKEN_USER user;
    char buf[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
  } info;
  DWORD size;
  bool result;

  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
    return false;

  result = GetTokenInformation(token, TokenUser, &info, sizeof(info),
                               &size) &&
           IsWellKnownSid(info.user.User.Sid, WinLocalSystemSid);
  CloseHandle(token);

  return result;
}

static bool isPlainDirectory(const std::string& path)
{
  DWORD attrs = GetFileAttributes(path.c_str());
  return (attrs != INVALID_FILE_ATTRIBUTES) &&
         (attrs & FILE_ATTRIBUTE_DIRECTORY) &&
         !(attrs & FILE_ATTRIBUTE_REPARSE_POINT);
}

// Only accept a folder that nobody else could have planted
static bool isOwnedBySystemOrAdmins(const std::string& path)
{
  PSID owner;
  PSECURITY_DESCRIPTOR sd;
  bool result;

  if (GetNamedSecurityInfo(path.c_str(), SE_FILE_OBJECT,
                           OWNER_SECURITY_INFORMATION, &owner,
                           nullptr, nullptr, nullptr, &sd) != ERROR_SUCCESS)
    return false;

  result = IsWellKnownSid(owner, WinLocalSystemSid) ||
           IsWellKnownSid(owner, WinBuiltinAdministratorsSid);
  LocalFree(sd);

  return result;
}

static bool createSystemDir(const std::string& path, const char* sddl)
{
  SECURITY_ATTRIBUTES sa;
  PSECURITY_DESCRIPTOR sd;
  PACL dacl;
  BOOL present, defaulted;
  bool result;

  if (!ConvertStringSecurityDescriptorToSecurityDescriptor(
        sddl, SDDL_REVISION_1, &sd, nullptr))
    return false;

  sa.nLength = sizeof(sa);
  sa.lpSecurityDescriptor = sd;
  sa.bInheritHandle = FALSE;

  if (CreateDirectory(path.c_str(), &sa)) {
    LocalFree(sd);
    return true;
  }

  result = false;
  if ((GetLastError() == ERROR_ALREADY_EXISTS) &&
      isPlainDirectory(path) && isOwnedBySystemOrAdmins(path)) {
    // Make sure nobody loosened the permissions since
    if (GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) &&
        (SetNamedSecurityInfo((char*)path.c_str(), SE_FILE_OBJECT,
                              DACL_SECURITY_INFORMATION |
                              PROTECTED_DACL_SECURITY_INFORMATION,
                              nullptr, nullptr, dacl,
                              nullptr) == ERROR_SUCCESS))
      result = true;
  }

  LocalFree(sd);
  return result;
}

std::string rfb::win32::getDataDir(const char* name)
{
  char base[MAX_PATH];
  bool system;
  std::string path;

  system = isLocalSystem();
  if (!SHGetSpecialFolderPath(nullptr, base,
                              system ? CSIDL_COMMON_APPDATA :
                                       CSIDL_LOCAL_APPDATA,
                              FALSE))
    return "";

  path = std::string(base) + "\\" + name;

  if (system) {
    if (!createSystemDir(path, dataDirSDDL))
      return "";
  } else {
    if (!CreateDirectory(path.c_str(), nullptr) &&
        (GetLastError() != ERROR_ALREADY_EXISTS))
      return "";
    if (!isPlainDirectory(path))
      return "";
  }

  return path;
}

std::string rfb::win32::getDataSubDir(const std::string& dir,
                                      const char* sub, bool adminsOnly)
{
  std::string path;

  if (dir.empty())
    return "";

  path = dir + "\\" + sub;
  if (adminsOnly && isLocalSystem())
    return createSystemDir(path, adminsDirSDDL) ? path : "";
  if (!CreateDirectory(path.c_str(), nullptr) &&
      (GetLastError() != ERROR_ALREADY_EXISTS))
    return "";
  if (!isPlainDirectory(path))
    return "";

  return path;
}
