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

#include <winvnc/SettingsKey.h>
#include <winvnc/VNCServerWin32.h>

#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <core/LogWriter.h>

using namespace winvnc;

static core::LogWriter vlog("SettingsKey");

// Full control for SYSTEM and Administrators, inherited by subkeys,
// nothing from the parent
static const char* SettingsSecurity = "D:P(A;OICI;KA;;;SY)(A;OICI;KA;;;BA)";

bool winvnc::lockServiceSettings()
{
  HKEY key;
  PSECURITY_DESCRIPTOR sd;
  BOOL present, defaulted;
  PACL dacl;
  LONG result;

  result = RegCreateKeyExA(HKEY_LOCAL_MACHINE,
                           VNCServerWin32::RegConfigPath, 0, nullptr,
                           REG_OPTION_NON_VOLATILE,
                           READ_CONTROL | WRITE_DAC, nullptr, &key,
                           nullptr);
  if (result != ERROR_SUCCESS) {
    vlog.error("Unable to open the service's settings: %ld", result);
    return false;
  }

  if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
        SettingsSecurity, SDDL_REVISION_1, &sd, nullptr)) {
    vlog.error("Unable to build the settings' security: %lu",
               GetLastError());
    RegCloseKey(key);
    return false;
  }
  if (!GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted)) {
    vlog.error("Unable to build the settings' security: %lu",
               GetLastError());
    LocalFree(sd);
    RegCloseKey(key);
    return false;
  }

  // SetSecurityInfo, not RegSetKeySecurity: it passes the change on to
  // subkeys
  result = SetSecurityInfo(key, SE_REGISTRY_KEY,
                           DACL_SECURITY_INFORMATION |
                           PROTECTED_DACL_SECURITY_INFORMATION,
                           nullptr, nullptr, dacl, nullptr);
  LocalFree(sd);
  RegCloseKey(key);
  if (result != ERROR_SUCCESS) {
    vlog.error("Unable to secure the service's settings: %ld", result);
    return false;
  }
  return true;
}

bool winvnc::serviceSettingsHavePassword()
{
  HKEY key;
  LONG result;

  result = RegOpenKeyExA(HKEY_LOCAL_MACHINE, VNCServerWin32::RegConfigPath,
                         0, KEY_QUERY_VALUE, &key);
  // There but closed even to us: there may well be one
  if (result != ERROR_SUCCESS)
    return result != ERROR_FILE_NOT_FOUND;
  result = RegQueryValueExA(key, "Password", nullptr, nullptr, nullptr,
                            nullptr);
  // The HeraldVNC password's hash, too
  if (result != ERROR_SUCCESS)
    result = RegQueryValueExA(key, "PasswordHash", nullptr, nullptr, nullptr,
                              nullptr);
  RegCloseKey(key);
  return result == ERROR_SUCCESS;
}
