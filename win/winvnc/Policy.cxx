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

#include <string.h>

#include <vector>

#include <core/LogWriter.h>
#include <core/i18n.h>

#include <winvnc/Policy.h>

using namespace winvnc;

static core::LogWriter vlog("Policy");

static const char* PolicyKey = "SOFTWARE\\Policies\\HeraldVNC\\Server";

// Longest string policy accepted (the access mode names are short)
static const DWORD MaxPolicyString = 255;

static PolicyRead readPolicy(const char* name, DWORD* type,
                             std::vector<BYTE>* data)
{
  DWORD size = 0;
  HKEY key;
  LONG result;

  if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, PolicyKey, 0,
                    KEY_READ | KEY_WOW64_64KEY, &key) != ERROR_SUCCESS)
    return PolicyRead::Missing;

  result = RegQueryValueExA(key, name, nullptr, type, nullptr, &size);
  if (result == ERROR_SUCCESS) {
    data->resize(size + 1);
    result = RegQueryValueExA(key, name, nullptr, type, data->data(),
                              &size);
    data->resize(size);
  }
  RegCloseKey(key);

  if (result == ERROR_FILE_NOT_FOUND)
    return PolicyRead::Missing;
  if (result != ERROR_SUCCESS)
    return PolicyRead::Invalid;
  return PolicyRead::Found;
}

PolicyRead winvnc::readPolicyDword(const char* name, unsigned long* value)
{
  std::vector<BYTE> data;
  DWORD type, v;
  PolicyRead r;

  r = readPolicy(name, &type, &data);
  if (r != PolicyRead::Found)
    return r;
  if ((type != REG_DWORD) || (data.size() != sizeof(v)))
    return PolicyRead::Invalid;
  memcpy(&v, data.data(), sizeof(v));
  *value = v;
  return PolicyRead::Found;
}

PolicyRead winvnc::readPolicyString(const char* name, std::string* value)
{
  std::vector<BYTE> data;
  DWORD type;
  PolicyRead r;

  r = readPolicy(name, &type, &data);
  if (r != PolicyRead::Found)
    return r;
  // Deployment tools often write REG_EXPAND_SZ; the values here have
  // nothing to expand, so take them as they are
  if (((type != REG_SZ) && (type != REG_EXPAND_SZ)) ||
      (data.size() > MaxPolicyString + 1))
    return PolicyRead::Invalid;
  // Up to the first NUL, whether or not the value has one
  std::string s((const char*)data.data(), data.size());
  *value = s.substr(0, s.find('\0'));
  return PolicyRead::Found;
}

bool winvnc::policyDword(const char* name, unsigned long* value)
{
  PolicyRead r = readPolicyDword(name, value);
  if (r == PolicyRead::Invalid)
    vlog.error(_("Ignoring policy %s: it isn't a REG_DWORD"), name);
  return r == PolicyRead::Found;
}

bool winvnc::policyString(const char* name, std::string* value)
{
  PolicyRead r = readPolicyString(name, value);
  if (r == PolicyRead::Invalid)
    vlog.error(_("Ignoring policy %s: it isn't a string of at most %lu "
                 "characters"), name, (unsigned long)MaxPolicyString);
  return r == PolicyRead::Found;
}

bool winvnc::indicatorDisabledByPolicy()
{
  unsigned long value = 0;
  return policyDword("DisableIndicator", &value) && value != 0;
}
