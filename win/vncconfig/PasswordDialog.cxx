/* Copyright (C) 2004-2005 RealVNC Ltd.  All Rights Reserved.
 * Copyright 2026 Mike Brady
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

#include "resource.h"
#include "PasswordDialog.h"

#include <core/i18n.h>

#include <rfb_win32/MsgBox.h>
#include <rfb/obfuscate.h>
#ifdef HAVE_NETTLE
#include <rfb/PasswordHash.h>
#endif

using namespace rfb;
using namespace win32;

PasswordDialog::PasswordDialog(const RegKey& rk, bool registryInsecure_,
                               bool longPassword_)
  : Dialog(GetModuleHandle(nullptr)), regKey(rk),
    registryInsecure(registryInsecure_), longPassword(longPassword_) {
}

bool PasswordDialog::showDialog(HWND owner) {
  return Dialog::showDialog(MAKEINTRESOURCE(IDD_AUTH_VNC_PASSWD), owner);
}

void PasswordDialog::initDialog() {
  if (longPassword) {
    SetWindowText(handle, _("HeraldVNC password"));
    SendDlgItemMessage(handle, IDC_PASSWORD1, EM_LIMITTEXT, 255, 0);
    SendDlgItemMessage(handle, IDC_PASSWORD2, EM_LIMITTEXT, 255, 0);
    setItemString(IDC_PASSWORD_NOTE,
                  _("Up to 255 characters; use a long one. It is stored "
                    "only as a salted hash. Viewers that speak RSA-AES "
                    "(TigerVNC 1.14 or later, the HeraldVNC viewer) log "
                    "in with it, and Apache Guacamole over TLSPlain with "
                    "the user name heraldvnc."));
    return;
  }
  // The VNC password format holds 8 characters: more would be dropped
  // without a word
  SetWindowText(handle, _("Classic VNC password"));
  SendDlgItemMessage(handle, IDC_PASSWORD1, EM_LIMITTEXT, 8, 0);
  SendDlgItemMessage(handle, IDC_PASSWORD2, EM_LIMITTEXT, 8, 0);
  setItemString(IDC_PASSWORD_NOTE,
                _("At most 8 characters, a limit of the classic VNC "
                  "password format. It is only obfuscated, not secret: "
                  "anyone who can read the settings can read it. For "
                  "older viewers, VncAuth and TLSVnc."));
  setItemToolTip(IDC_PASSWORD1,
                 _("At most 8 characters: the VNC password format holds no "
                   "more. Windows account logins don't have this limit."));
}

bool PasswordDialog::onOk() {
  std::string password1(getItemString(IDC_PASSWORD1));
  std::string password2(getItemString(IDC_PASSWORD2));
  if (password1.empty()) {
    MsgBox(nullptr, _("Enter a password."), MB_ICONEXCLAMATION | MB_OK);
    return false;
  }
  if (password1 != password2) {
    MsgBox(nullptr, "The supplied passwords do not match",
           MB_ICONEXCLAMATION | MB_OK);
    return false;
  }
#ifdef HAVE_NETTLE
  if (longPassword && password1.size() < 8) {
    MsgBox(nullptr, _("A HeraldVNC password should be long: use at "
                      "least 8 characters."),
           MB_ICONEXCLAMATION | MB_OK);
    return false;
  }
#endif
  if (registryInsecure &&
      (MsgBox(nullptr, "Please note that your password cannot be stored securely on this system.  "
                 "Are you sure you wish to continue?",
              MB_YESNO | MB_ICONWARNING) == IDNO))
    return false;
#ifdef HAVE_NETTLE
  if (longPassword) {
    try {
      std::string hash = makePasswordHash(password1.c_str());
      regKey.setString("PasswordHash", hash.c_str());
    } catch (std::exception& e) {
      MsgBox(nullptr, e.what(), MB_ICONEXCLAMATION | MB_OK);
      return false;
    }
    return true;
  }
#endif
  std::vector<uint8_t> obfPwd = obfuscate(password1.c_str());
  regKey.setBinary("Password", obfPwd.data(), obfPwd.size());
  return true;
}
