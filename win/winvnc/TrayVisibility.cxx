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

#include <winvnc/TrayVisibility.h>

#include <windows.h>
#include <shlobj.h>
#include <wchar.h>

#include <string>
#include <vector>

#include <core/LogWriter.h>

using namespace winvnc;

static core::LogWriter vlog("TrayVisibility");

static const wchar_t* IconSettings = L"Control Panel\\NotifyIconSettings";
static const wchar_t* OurKey = L"Software\\HeraldVNC\\Tray";
static const wchar_t* OurValue = L"Shown";

// No IsPromoted value at all: Windows' default, hidden
static const DWORD NoValue = 2;

// ExecutablePath may start with a known folder, e.g.
// "{6D809377-6AF0-444B-8957-A3773F02200E}\HeraldVNC\heraldvnc-server.exe"
static std::wstring expandKnownFolder(const std::wstring& path)
{
  GUID id;
  PWSTR folder;
  std::wstring out;

  if ((path.size() < 38) || (path[0] != L'{') || (path[37] != L'}'))
    return path;
  if (swscanf(path.c_str(),
              L"{%8lx-%4hx-%4hx-%2hhx%2hhx-%2hhx%2hhx%2hhx%2hhx%2hhx%2hhx}",
              &id.Data1, &id.Data2, &id.Data3, &id.Data4[0], &id.Data4[1],
              &id.Data4[2], &id.Data4[3], &id.Data4[4], &id.Data4[5],
              &id.Data4[6], &id.Data4[7]) != 11)
    return path;
  if (SHGetKnownFolderPath(id, 0, nullptr, &folder) != S_OK)
    return path;
  out = folder;
  CoTaskMemFree(folder);
  return out + path.substr(38);
}

static std::wstring ownPath()
{
  wchar_t buf[MAX_PATH];
  DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
  if ((n == 0) || (n >= MAX_PATH))
    return L"";
  return std::wstring(buf, n);
}

// The NotifyIconSettings subkeys that belong to this program
static std::vector<std::wstring> ourIconKeys()
{
  std::vector<std::wstring> keys;
  std::wstring self = ownPath();
  HKEY root;

  if (self.empty() ||
      (RegOpenKeyExW(HKEY_CURRENT_USER, IconSettings, 0, KEY_READ,
                     &root) != ERROR_SUCCESS))
    return keys;

  for (DWORD i = 0; ; i++) {
    wchar_t name[256];
    DWORD nameLen = 256;
    wchar_t path[MAX_PATH * 2];
    DWORD size = sizeof(path) - sizeof(wchar_t);
    DWORD type;

    if (RegEnumKeyExW(root, i, name, &nameLen, nullptr, nullptr, nullptr,
                      nullptr) != ERROR_SUCCESS)
      break;
    if ((RegGetValueW(root, name, L"ExecutablePath", RRF_RT_REG_SZ, &type,
                      path, &size) != ERROR_SUCCESS))
      continue;
    if (_wcsicmp(expandKnownFolder(path).c_str(), self.c_str()) == 0)
      keys.push_back(name);
  }
  RegCloseKey(root);
  return keys;
}

static DWORD promoted(const std::wstring& key)
{
  DWORD v, size = sizeof(v);
  std::wstring path = std::wstring(IconSettings) + L"\\" + key;
  if (RegGetValueW(HKEY_CURRENT_USER, path.c_str(), L"IsPromoted",
                   RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS)
    return NoValue;
  return v;
}

static bool setPromoted(const std::wstring& key, DWORD v)
{
  std::wstring path = std::wstring(IconSettings) + L"\\" + key;
  LSTATUS err;
  if (v == NoValue) {
    err = RegDeleteKeyValueW(HKEY_CURRENT_USER, path.c_str(), L"IsPromoted");
    return (err == ERROR_SUCCESS) || (err == ERROR_FILE_NOT_FOUND);
  }
  return RegSetKeyValueW(HKEY_CURRENT_USER, path.c_str(), L"IsPromoted",
                         REG_DWORD, &v, sizeof(v)) == ERROR_SUCCESS;
}

// What we changed: "key=old value" pairs, one per line
static std::wstring readChanged()
{
  wchar_t buf[4096];
  DWORD size = sizeof(buf) - sizeof(wchar_t);
  if (RegGetValueW(HKEY_CURRENT_USER, OurKey, OurValue, RRF_RT_REG_SZ,
                   nullptr, buf, &size) != ERROR_SUCCESS)
    return L"";
  return buf;
}

static bool writeChanged(const std::wstring& changed)
{
  if (changed.empty()) {
    LSTATUS err = RegDeleteKeyValueW(HKEY_CURRENT_USER, OurKey, OurValue);
    return (err == ERROR_SUCCESS) || (err == ERROR_FILE_NOT_FOUND);
  }
  HKEY k;
  if (RegCreateKeyExW(HKEY_CURRENT_USER, OurKey, 0, nullptr, 0, KEY_WRITE,
                      nullptr, &k, nullptr) != ERROR_SUCCESS)
    return false;
  LSTATUS err = RegSetValueExW(k, OurValue, 0, REG_SZ,
                               (const BYTE*)changed.c_str(),
                               (changed.size() + 1) * sizeof(wchar_t));
  RegCloseKey(k);
  return err == ERROR_SUCCESS;
}


TrayVisibility::TrayVisibility()
  : shown(!readChanged().empty()), warned(false)
{
}

void TrayVisibility::update(bool connected)
{
  if (connected && !shown)
    shown = showIcon();
  else if (!connected && shown)
    restore();
}

bool TrayVisibility::showIcon()
{
  std::vector<std::wstring> keys = ourIconKeys();
  std::wstring changed;

  // Explorer adds the key once it has seen our icon; try again later
  if (keys.empty()) {
    if (!warned)
      vlog.debug("No taskbar setting for our tray icon yet");
    warned = true;
    return false;
  }

  for (const std::wstring& key : keys) {
    DWORD old = promoted(key);
    if (old == 1)
      continue;
    changed += key + L"=" + std::to_wstring(old) + L"\n";
  }
  if (changed.empty())
    return true;  // the user shows it already: nothing to put back

  // Remember first, so a crash can't leave it changed and forgotten
  if (!writeChanged(changed)) {
    vlog.error("Unable to remember the tray icon's taskbar setting");
    return false;
  }
  for (const std::wstring& key : keys) {
    if ((promoted(key) != 1) && !setPromoted(key, 1))
      vlog.error("Unable to show the tray icon on the taskbar");
  }
  vlog.info("Showing the tray icon on the taskbar while someone is "
            "connected");
  return true;
}

void TrayVisibility::restore()
{
  std::wstring changed = readChanged();
  size_t pos = 0;

  while (pos < changed.size()) {
    size_t end = changed.find(L'\n', pos);
    if (end == std::wstring::npos)
      end = changed.size();
    std::wstring line = changed.substr(pos, end - pos);
    pos = end + 1;

    size_t eq = line.find(L'=');
    if (eq == std::wstring::npos)
      continue;
    std::wstring key = line.substr(0, eq);
    DWORD old = wcstoul(line.c_str() + eq + 1, nullptr, 10);
    // Only if it's still what we set: the user may have chosen since
    if ((key.find(L'\\') == std::wstring::npos) && (promoted(key) == 1))
      setPromoted(key, old);
  }

  if (!writeChanged(L"")) {
    vlog.error("Unable to forget the tray icon's taskbar setting");
    return;
  }
  shown = false;
  vlog.info("Put the tray icon's taskbar setting back");
}
