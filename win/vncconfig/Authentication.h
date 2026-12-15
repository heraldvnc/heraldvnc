/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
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
#ifndef WINVNCCONF_AUTHENTICATION
#define WINVNCCONF_AUTHENTICATION

// How people log in (D59), as HeraldVNC thinks of it rather than as a grid
// of encryption and authentication: direct viewers over RSA-AES, with a
// Windows account and/or the VNC password; Apache Guacamole's guacd over
// anonymous TLS; X.509 if there is a certificate; and, only if asked
// for, the unencrypted kinds. Security types the page doesn't show are
// kept as they were.

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <list>
#include <string>

#include "PasswordDialog.h"
#include "resource.h"

#include <core/Configuration.h>
#include <core/i18n.h>

#include <rfb_win32/Dialog.h>
#include <rfb_win32/Registry.h>
#include <rfb_win32/MsgBox.h>
#include <rfb_win32/resource.h>
#include <rfb/SecurityServer.h>
#include <rfb/SSecurityVncAuth.h>
#ifdef HAVE_NETTLE
#include <rfb/SSecurityRSAAES.h>
#include <rfb/PasswordHash.h>
#endif

namespace rfb {

  namespace win32 {

    class SecPage : public PropSheetPage {
    public:
      // ROOT: HKLM for the service's settings, HKCU for user mode
      SecPage(const RegKey& rk, HKEY root_)
        : PropSheetPage(GetModuleHandle(nullptr),
                        MAKEINTRESOURCE(IDD_SECURITY)),
          regKey(rk), root(root_) {}

      void initDialog() override {
        types.clear();
        for (core::EnumListEntry e : SecurityServer::secTypes)
          types.push_back(e.getValueStr());

        bool ra2 = has("RA2_256") || has("RA2");
        bool account = false, vncPassword = false;
#ifdef HAVE_NETTLE
        bool requireUsername = SSecurityRSAAES::requireUsername;
        for (core::EnumListEntry e : SSecurityRSAAES::ra2Login) {
          if (e == "Account")
            account = true;
          else if (e == "VncPassword")
            vncPassword = true;
        }
        if (requireUsername) {
          account = true;
          vncPassword = false;
        }
#else
        enableItem(IDC_LOGIN_ACCOUNT, false);
        enableItem(IDC_LOGIN_VNCPASS, false);
#endif
        // X.509 follows the same two choices
        if (has("X509Plain"))
          account = true;
        if (has("X509Vnc"))
          vncPassword = true;
        setItemChecked(IDC_LOGIN_ACCOUNT, ra2 && account);
        setItemChecked(IDC_LOGIN_VNCPASS, ra2 && vncPassword);
        setItemChecked(IDC_GUAC_ACCOUNT, has("TLSPlain"));
        setItemChecked(IDC_GUAC_VNCPASS, has("TLSVnc"));
        setItemChecked(IDC_USE_X509, has("X509Plain") || has("X509Vnc"));
        setItemChecked(IDC_LEGACY_VNCAUTH, has("VncAuth"));
        setItemChecked(IDC_LEGACY_NONE, has("None"));
        showServerKey(ra2);
        toolTips();
        update();
      }

      // The fingerprints the server published (D94), to compare with what
      // a viewer shows on a first connection. Only the server can read the
      // key itself.
      void showServerKey(bool ra2) {
        std::string shortForm, sha256;
        try {
          RegKey key;
          key.openKey(RegKey(root), "Software\\HeraldVNC\\ServerKey", true);
          shortForm = key.getString("Fingerprint", "");
          sha256 = key.getString("SHA256", "");
        } catch (std::exception&) {
        }
        if (!shortForm.empty() && !sha256.empty())
          setItemString(IDC_SERVER_KEY,
                        (shortForm + "    " + sha256).c_str());
        else if (ra2)
          setItemString(IDC_SERVER_KEY,
                        _("Shown once the server has run with RSA-AES on."));
        else
          setItemString(IDC_SERVER_KEY, _("RSA-AES is off."));
      }

      // What each choice allows, in more words than fit on the page
      void toolTips() {
        setItemToolTip(IDC_LOGIN_ACCOUNT,
          _("Viewers log in with a Windows account on this computer: an "
            "administrator, or a member of the HeraldVNC Users group (the "
            "PlainUsers setting). Windows checks the password, and the "
            "name is shown as verified."));
        setItemToolTip(IDC_LOGIN_VNCPASS,
          _("Viewers log in with the HeraldVNC password set here: long "
            "(up to 255 characters) and stored only as a salted hash. "
            "Everyone who connects this way shares it, so any name they "
            "type is shown marked \"(unverified)\"."));
        setItemToolTip(IDC_AUTH_VNC_PASSWD,
          _("The shared HeraldVNC password: up to 255 characters, kept "
            "as a salted hash. Only viewers that speak RSA-AES can use "
            "it; older ones need the classic password."));
        setItemToolTip(IDC_AUTH_CLASSIC_PASSWD,
          _("The classic VNC password: at most 8 characters, a limit of "
            "the old format, and only obfuscated, not secret. For older "
            "viewers (VncAuth) and Guacamole over TLSVnc."));
        setItemToolTip(IDC_GUAC_ACCOUNT,
          _("For Apache Guacamole: guacd logs in with a Windows account, or with "
            "the HeraldVNC password under the user name heraldvnc. "
            "The connection to guacd is encrypted, but anonymous (no "
            "certificate), so keep guacd on this computer or on a network "
            "you trust. Guacamole's own login decides who may use the "
            "connection."));
        setItemToolTip(IDC_GUAC_VNCPASS,
          _("For Apache Guacamole: guacd logs in with the VNC password. "
            "Encrypted, but anonymous (no certificate): keep guacd on this "
            "computer or on a network you trust."));
        setItemToolTip(IDC_USE_X509,
          _("Also offer TLS with a certificate, so that viewers can check "
            "they reached this computer. The same login choices as above "
            "apply."));
        setItemToolTip(IDC_LOAD_CERT,
          _("The certificate, as a PEM file."));
        setItemToolTip(IDC_LOAD_CERTKEY,
          _("The certificate's private key, as a PEM file. Keep it where "
            "only administrators can read it."));
        setItemToolTip(IDC_LEGACY_VNCAUTH,
          _("The classic VNC password check, without encryption: anyone on "
            "the network path can watch the session and work out the "
            "password. Only for old viewers, on a network you trust."));
        setItemToolTip(IDC_LEGACY_NONE,
          _("No password and no encryption: anyone who can reach this "
            "computer's VNC port gets in. Only for testing."));
      }

      bool onCommand(int id, int /*cmd*/) override {
        if (id == IDC_AUTH_VNC_PASSWD) {
          PasswordDialog passwdDlg(regKey, registryInsecure, true);
          passwdDlg.showDialog(handle);
        } else if (id == IDC_AUTH_CLASSIC_PASSWD) {
          PasswordDialog passwdDlg(regKey, registryInsecure, false);
          passwdDlg.showDialog(handle);
        } else if (id == IDC_LOAD_CERT) {
          chooseFile("X509Cert", _("X.509 certificate"),
                     _("X.509 certificates"), "*.crt;*.cer;*.pem");
        } else if (id == IDC_LOAD_CERTKEY) {
          chooseFile("X509Key", _("X.509 key"), _("X.509 keys"),
                     "*.key;*.pem");
        }
        update();
        setChanged(true);
        return true;
      }

      bool onOk() override {
        bool account = isItemChecked(IDC_LOGIN_ACCOUNT);
        bool vncPassword = isItemChecked(IDC_LOGIN_VNCPASS);
        bool x509 = isItemChecked(IDC_USE_X509);
        std::list<std::string> chosen;

        // Most wanted first: the server offers them in this order
        if (account || vncPassword) {
          chosen.push_back("RA2_256");
          chosen.push_back("RA2");
        }
        if (x509 && account)
          chosen.push_back("X509Plain");
        if (x509 && vncPassword)
          chosen.push_back("X509Vnc");
        if (isItemChecked(IDC_GUAC_ACCOUNT))
          chosen.push_back("TLSPlain");
        if (isItemChecked(IDC_GUAC_VNCPASS))
          chosen.push_back("TLSVnc");
        if (isItemChecked(IDC_LEGACY_VNCAUTH))
          chosen.push_back("VncAuth");
        if (isItemChecked(IDC_LEGACY_NONE))
          chosen.push_back("None");
        // What this page doesn't show stays
        for (const std::string& t : types) {
          if (!shown(t) &&
              std::find(chosen.begin(), chosen.end(), t) == chosen.end())
            chosen.push_back(t);
        }

        if (chosen.empty()) {
          MsgBox(nullptr, _("With no way to log in selected, nobody could "
                            "connect. Select at least one."),
                 MB_ICONERROR | MB_OK);
          return false;
        }
        if (isItemChecked(IDC_LEGACY_NONE) &&
            MsgBox(nullptr, _("\"No password\" lets anyone who can reach "
                              "this computer see and control it. Allow "
                              "it anyway?"),
                   MB_ICONWARNING | MB_YESNO) != IDYES)
          return false;
        if (isItemChecked(IDC_LEGACY_VNCAUTH) &&
            MsgBox(nullptr, _("Without encryption, the session can be "
                              "read on the network and the VNC password "
                              "worked out from it. Allow it anyway?"),
                   MB_ICONWARNING | MB_YESNO) != IDYES)
          return false;

        // Two passwords (D76): the HeraldVNC one for the RSA-AES login,
        // the classic 8-character one for VncAuth and TLSVnc
        bool usesClassic = isItemChecked(IDC_GUAC_VNCPASS) ||
                           isItemChecked(IDC_LEGACY_VNCAUTH);
#ifdef HAVE_NETTLE
        if (vncPassword)
          verifyHeraldPassword(regKey);
        else if (haveHeraldPassword() &&
                 MsgBox(nullptr,
                        _("No way to log in uses the HeraldVNC password "
                          "any more, but one is still stored.\nDo you "
                          "want to remove it?"),
                        MB_ICONWARNING | MB_YESNO) == IDYES) {
          regKey.setString("PasswordHash", "");
        }
#else
        usesClassic = usesClassic || vncPassword;
#endif
        if (usesClassic)
          verifyVncPassword(regKey);
        else if (haveVncPassword() &&
                 MsgBox(nullptr,
                        _("No way to log in uses the classic VNC password "
                          "any more, but one is still stored.\nDo you want "
                          "to remove it?"),
                        MB_ICONWARNING | MB_YESNO) == IDYES) {
          regKey.setBinary("Password", nullptr, 0);
        }

        std::string list;
        for (const std::string& t : chosen)
          list += (list.empty() ? "" : ",") + t;
        regKey.setString("SecurityTypes", list.c_str());
#ifdef HAVE_NETTLE
        if (account || vncPassword) {
          std::string login;
          if (account)
            login = "Account";
          if (vncPassword)
            login += login.empty() ? "VncPassword" : ",VncPassword";
          regKey.setString("RA2Login", login.c_str());
          // The page decides now: RequireUsername would allow accounts
          // only
          regKey.setBool("RequireUsername", false);
        }
#endif
        return true;
      }

      void setWarnPasswdInsecure(bool warn) {
        registryInsecure = warn;
      }

      static bool haveVncPassword() {
        std::string password, passwordReadOnly;
        SSecurityVncAuth::vncAuthPasswd.getVncAuthPasswd(&password, &passwordReadOnly);
        return !password.empty();
      }

      static void verifyVncPassword(const RegKey& regKey) {
        if (!haveVncPassword()) {
          MsgBox(nullptr,
                 _("A way to log in with the classic VNC password is "
                   "selected, but no password is set.\nThe password "
                   "dialog will now be shown."),
                 MB_ICONINFORMATION | MB_OK);
          PasswordDialog passwd(regKey, registryInsecure, false);
          passwd.showDialog();
        }
      }

#ifdef HAVE_NETTLE
      static bool haveHeraldPassword() {
        return isPasswordHash(passwordHash);
      }

      static void verifyHeraldPassword(const RegKey& regKey) {
        if (!haveHeraldPassword()) {
          MsgBox(nullptr,
                 _("The HeraldVNC password login is selected, but no "
                   "password is set.\nThe password dialog will now be "
                   "shown."),
                 MB_ICONINFORMATION | MB_OK);
          PasswordDialog passwd(regKey, registryInsecure, true);
          passwd.showDialog();
        }
      }
#endif

    protected:
      bool has(const char* type) const {
        return std::find(types.begin(), types.end(), type) != types.end();
      }

      static bool shown(const std::string& t) {
        static const char* const onPage[] = {
          "RA2_256", "RA2", "X509Plain", "X509Vnc", "TLSPlain", "TLSVnc",
          "VncAuth", "None"
        };
        for (const char* p : onPage) {
          if (t == p)
            return true;
        }
        return false;
      }

      // Only what can take effect is available
      void update() {
        bool classic = isItemChecked(IDC_GUAC_VNCPASS) ||
                       isItemChecked(IDC_LEGACY_VNCAUTH);
        bool x509 = isItemChecked(IDC_USE_X509);
        enableItem(IDC_AUTH_VNC_PASSWD, isItemChecked(IDC_LOGIN_VNCPASS));
        enableItem(IDC_AUTH_CLASSIC_PASSWD, classic);
        enableItem(IDC_LOAD_CERT, x509);
        enableItem(IDC_LOAD_CERTKEY, x509);
      }

      void chooseFile(const char* valueName, const char* title,
                      const char* what, const char* patterns) {
        OPENFILENAME ofn;
        char filename[MAX_PATH] = "";
        std::string filter;

        filter = std::string(what) + " (" + patterns + ")";
        filter += '\0';
        filter += patterns;
        filter += '\0';
        filter += _("All");
        filter += '\0';
        filter += "*.*";
        filter += '\0';

        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = handle;
        ofn.lpstrFile = filename;
        ofn.nMaxFile = sizeof(filename);
        ofn.lpstrFilter = filter.c_str();
        ofn.nFilterIndex = 1;
        ofn.lpstrTitle = title;
        ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
        // Under the setting's own name (it used to be stored under the
        // dialog's title, which nothing read)
        if (GetOpenFileName(&ofn) == TRUE)
          regKey.setString(valueName, filename);
      }

      RegKey regKey;
      HKEY root;
      std::list<std::string> types;
      static bool registryInsecure;
    };

  };

  bool SecPage::registryInsecure = false;

};

#endif
