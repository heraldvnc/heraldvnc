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

// -=- Policy.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <winsock2.h>
#include <windows.h>

#include <winvnc/Policy.h>

static const char* PolicyKey = "SOFTWARE\\Policies\\HeraldVNC\\Server";

bool winvnc::policyDword(const char* name, unsigned long* value)
{
  DWORD v = 0, size = sizeof(v), type;
  HKEY key;
  bool found;

  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, PolicyKey, 0,
                    KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
    return false;
  found = (RegQueryValueExA(key, name, nullptr, &type, (BYTE*)&v,
                            &size) == ERROR_SUCCESS) && (type == REG_DWORD);
  RegCloseKey(key);
  if (found)
    *value = v;
  return found;
}

bool winvnc::policyString(const char* name, std::string* value)
{
  char buf[256];
  DWORD size = sizeof(buf) - 1, type;
  HKEY key;
  bool found;

  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, PolicyKey, 0,
                    KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
    return false;
  found = (RegQueryValueExA(key, name, nullptr, &type, (BYTE*)buf,
                            &size) == ERROR_SUCCESS) && (type == REG_SZ);
  RegCloseKey(key);
  if (found) {
    buf[size < sizeof(buf) ? size : sizeof(buf) - 1] = '\0';
    *value = buf;
  }
  return found;
}

bool winvnc::indicatorDisabledByPolicy()
{
  unsigned long value = 0;
  return policyDword("DisableIndicator", &value) && value != 0;
}
