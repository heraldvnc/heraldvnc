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

#include <winvnc/InstallCheck.h>

#include <aclapi.h>
#include <sddl.h>
#include <string.h>

using namespace winvnc::install;

// What lets someone change each kind of object
static const DWORD folderChanges =
  FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_DELETE_CHILD | DELETE |
  WRITE_DAC | WRITE_OWNER | GENERIC_WRITE | GENERIC_ALL;
static const DWORD fileChanges =
  FILE_WRITE_DATA | FILE_APPEND_DATA | DELETE | WRITE_DAC | WRITE_OWNER |
  GENERIC_WRITE | GENERIC_ALL;
// GENERIC_WRITE on a folder is adding to it, which a folder above may allow
static const DWORD ancestorChanges =
  FILE_DELETE_CHILD | DELETE | WRITE_DAC | WRITE_OWNER | GENERIC_ALL;

// NT SERVICE\TrustedInstaller, which owns much of Windows
static const char* trustedInstaller =
  "S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464";

static std::string sidString(PSID sid)
{
  char* str;
  std::string result;

  if (!ConvertSidToStringSidA(sid, &str))
    return "an unknown account";
  result = str;
  LocalFree(str);
  return result;
}

static bool isTrusted(PSID sid)
{
  // CREATOR OWNER only says what new objects inherit, and OWNER RIGHTS
  // is about the owner, who is checked on its own
  if (IsWellKnownSid(sid, WinLocalSystemSid) ||
      IsWellKnownSid(sid, WinBuiltinAdministratorsSid) ||
      IsWellKnownSid(sid, WinCreatorOwnerSid) ||
      IsWellKnownSid(sid, WinCreatorOwnerRightsSid))
    return true;
  return sidString(sid) == trustedInstaller;
}

bool winvnc::install::onlyAdminsCanChange(PSECURITY_DESCRIPTOR sd,
                                          Kind kind, std::string* who)
{
  PSID owner;
  BOOL defaulted, present;
  PACL dacl;
  ACL_SIZE_INFORMATION info;
  DWORD changes;

  switch (kind) {
  case Kind::Folder:   changes = folderChanges;   break;
  case Kind::File:     changes = fileChanges;     break;
  default:             changes = ancestorChanges; break;
  }

  // The owner can always rewrite the permissions
  if (!GetSecurityDescriptorOwner(sd, &owner, &defaulted) || !owner) {
    *who = "nobody known (no owner)";
    return false;
  }
  if (!isTrusted(owner)) {
    *who = sidString(owner) + " (the owner)";
    return false;
  }

  if (!GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted)) {
    *who = "nobody known (unreadable permissions)";
    return false;
  }
  if (!present || !dacl) {
    *who = "everyone (no permissions set)";
    return false;
  }
  if (!GetAclInformation(dacl, &info, sizeof(info), AclSizeInformation)) {
    *who = "nobody known (unreadable permissions)";
    return false;
  }

  // Only allowing entries count: a denying one can't make it worse, and
  // ignoring them is on the safe side
  for (DWORD i = 0; i < info.AceCount; i++) {
    ACE_HEADER* header;

    if (!GetAce(dacl, i, (void**)&header)) {
      *who = "nobody known (unreadable permissions)";
      return false;
    }
    if (header->AceFlags & INHERIT_ONLY_ACE)
      continue;
    switch (header->AceType) {
    case ACCESS_ALLOWED_ACE_TYPE:
    case ACCESS_ALLOWED_CALLBACK_ACE_TYPE:
      {
        // Both start with a mask and the SID
        ACCESS_ALLOWED_ACE* ace = (ACCESS_ALLOWED_ACE*)header;
        PSID sid = (PSID)&ace->SidStart;
        if ((ace->Mask & changes) && !isTrusted(sid)) {
          *who = sidString(sid);
          return false;
        }
      }
      break;
    case ACCESS_DENIED_ACE_TYPE:
    case ACCESS_DENIED_CALLBACK_ACE_TYPE:
    case SYSTEM_AUDIT_ACE_TYPE:
    case SYSTEM_ALARM_ACE_TYPE:
    case SYSTEM_MANDATORY_LABEL_ACE_TYPE:
      break;
    default:
      // Nothing we know of puts others on files: be careful
      *who = "nobody known (an unusual permission entry)";
      return false;
    }
  }

  return true;
}

// "S-1-5-11 (the owner)" as "NT AUTHORITY\Authenticated Users (the
// owner)", where Windows knows the name
static std::string accountName(const std::string& who)
{
  PSID sid;
  char name[256], domain[256];
  DWORD nameLen = sizeof(name), domainLen = sizeof(domain);
  SID_NAME_USE use;
  size_t end = who.find(' ');
  std::string sidPart = who.substr(0, end);
  std::string rest = end == std::string::npos ? "" : who.substr(end);
  bool found;

  if (sidPart.compare(0, 2, "S-") != 0 ||
      !ConvertStringSidToSidA(sidPart.c_str(), &sid))
    return who;
  found = LookupAccountSidA(nullptr, sid, name, &nameLen, domain,
                            &domainLen, &use);
  LocalFree(sid);
  if (!found)
    return who;
  return (domain[0] ? std::string(domain) + "\\" : std::string()) + name +
         rest;
}

// Checks one path; on trouble, says so in problem
static bool checkPath(const std::string& path, Kind kind,
                      std::string* problem)
{
  PSECURITY_DESCRIPTOR sd;
  DWORD attrs, result;
  std::string who;
  bool ok;

  // A link would make what we check something else than what's used
  attrs = GetFileAttributesA(path.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES) {
    *problem = "\"" + path + "\" can't be read";
    return false;
  }
  if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
    *problem = "\"" + path + "\" is a link";
    return false;
  }

  result = GetNamedSecurityInfoA(path.c_str(), SE_FILE_OBJECT,
                                 OWNER_SECURITY_INFORMATION |
                                 DACL_SECURITY_INFORMATION,
                                 nullptr, nullptr, nullptr, nullptr, &sd);
  if (result != ERROR_SUCCESS) {
    *problem = "the permissions of \"" + path + "\" can't be read";
    return false;
  }
  ok = onlyAdminsCanChange(sd, kind, &who);
  LocalFree(sd);
  if (!ok)
    *problem = "\"" + path + "\" can be changed by " + accountName(who);
  return ok;
}

static bool endsWith(const std::string& s, const char* suffix)
{
  size_t n = strlen(suffix);
  return s.size() >= n && _stricmp(s.c_str() + s.size() - n, suffix) == 0;
}

bool winvnc::install::checkInstallFolder(const std::string& exePath,
                                         std::string* problem)
{
  WIN32_FIND_DATAA found;
  HANDLE find;
  size_t slash;
  std::string folder, path;

  // A local drive: C:\...
  if (exePath.size() < 4 || exePath[1] != ':' || exePath[2] != '\\') {
    *problem = "\"" + exePath + "\" isn't on a local drive";
    return false;
  }
  if (GetDriveTypeA(exePath.substr(0, 3).c_str()) != DRIVE_FIXED) {
    *problem = "\"" + exePath + "\" isn't on a fixed drive";
    return false;
  }

  slash = exePath.rfind('\\');
  folder = exePath.substr(0, slash);
  if (folder.size() < 3) {
    *problem = "\"" + exePath + "\" is at the top of the drive";
    return false;
  }

  if (!checkPath(folder, Kind::Folder, problem))
    return false;

  // Every program and DLL in it, the server itself among them
  find = FindFirstFileA((folder + "\\*").c_str(), &found);
  if (find == INVALID_HANDLE_VALUE) {
    *problem = "\"" + folder + "\" can't be read";
    return false;
  }
  do {
    std::string name = found.cFileName;
    if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
      continue;
    if (!endsWith(name, ".exe") && !endsWith(name, ".dll"))
      continue;
    if (!checkPath(folder + "\\" + name, Kind::File, problem)) {
      FindClose(find);
      return false;
    }
  } while (FindNextFileA(find, &found));
  FindClose(find);

  // And the folders above, the drive's root included
  path = folder;
  while ((slash = path.rfind('\\')) != std::string::npos && slash >= 2) {
    path = path.substr(0, slash);
    if (path.size() == 2)
      path += "\\";
    if (!checkPath(path, Kind::Ancestor, problem))
      return false;
    if (path.size() == 3)
      break;
  }

  return true;
}
