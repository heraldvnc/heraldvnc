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

// -=- Access.h
//
// Two pages: Access, who gets in and how (the access mode, D21, D36), and
// Notifications, what the person at the PC sees (D35). A value the
// organisation set by policy (HKLM\SOFTWARE\Policies\HeraldVNC\Server) is
// shown greyed out with a note (HV-APP-1): the server ignores the setting
// it would replace.

#ifndef WINVNCCONF_ACCESS
#define WINVNCCONF_ACCESS

#include <string>

#include <core/i18n.h>

#include <rfb_win32/Dialog.h>
#include <rfb_win32/Registry.h>

#include <winvnc/Shared.h>
#include <winvnc/Notifier.h>
#include <winvnc/Policy.h>

namespace rfb {

  namespace win32 {

    // The helpers both pages use: each value comes from the policy when
    // the organization set one, and is then locked
    class PolicyPage : public PropSheetPage {
    public:
      PolicyPage(const RegKey& rk, int id)
        : PropSheetPage(GetModuleHandle(nullptr), MAKEINTRESOURCE(id)),
          regKey(rk), anyPolicy(false), loading(false) {}

      bool onCommand(int /*id*/, int /*cmd*/) override {
        if (!loading)
          setChanged(true);
        return false;
      }

    protected:
      static bool policySet(const char* name) {
        std::string s;
        unsigned long v;
        return winvnc::policyString(name, &s) || winvnc::policyDword(name, &v);
      }

      void lock(int id, bool byPolicy) {
        enableItem(id, !byPolicy);
        if (byPolicy)
          anyPolicy = true;
      }

      void number(int id, const char* name, int def) {
        unsigned long v;
        bool byPolicy = winvnc::policyDword(name, &v);
        setItemInt(id, byPolicy ? (int)v : regKey.getInt(name, def));
        lock(id, byPolicy);
      }

      void flag(int id, const char* name, bool def) {
        unsigned long v;
        bool byPolicy = winvnc::policyDword(name, &v);
        setItemChecked(id, byPolicy ? v != 0 : regKey.getBool(name, def));
        lock(id, byPolicy);
      }

      void saveNumber(int id, const char* name, int lo, int hi) {
        if (policySet(name))
          return;
        int v = getItemInt(id);
        regKey.setInt(name, v < lo ? lo : (v > hi ? hi : v));
      }

      void saveFlag(int id, const char* name) {
        if (!policySet(name))
          regKey.setBool(name, isItemChecked(id));
      }

      // The note under the page; extra is said after the usual one
      void policyNote(const std::string& extra = "") {
        std::string note;
        if (anyPolicy)
          note = _("Settings shown grayed out are set by your organization.");
        if (!extra.empty()) {
          if (!note.empty())
            note += " ";
          note += extra;
        }
        setItemString(IDC_POLICY_NOTE, note.c_str());
      }

      RegKey regKey;
      bool anyPolicy;
      bool loading;
    };

    class AccessPage : public PolicyPage {
    public:
      AccessPage(const RegKey& rk) : PolicyPage(rk, IDD_ACCESS) {}

      void initDialog() override {
        loading = true;
        anyPolicy = false;

        HWND combo = GetDlgItem(handle, IDC_ACCESS_MODE);
        SendMessage(combo, CB_RESETCONTENT, 0, 0);
        for (int m = 0; m <= (int)herald::access::Mode::RequireReject; m++)
          SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)modeLabel(m));

        std::string mode = regKey.getString("AccessMode", "AllowUnlessRefused");
        bool modePolicy = winvnc::policyString("AccessMode", &mode);
        herald::access::Mode m;
        if (!herald::access::parseMode(mode, &m))
          m = herald::access::Mode::AllowUnlessRefused;
        SendMessage(combo, CB_SETCURSEL, (int)m, 0);
        lock(IDC_ACCESS_MODE, modePolicy);

        number(IDC_ALLOW_SECONDS, "AllowSeconds", 10);
        number(IDC_PROMPT_SECONDS, "PromptSeconds", 30);
        number(IDC_APPROVAL_MINUTES, "ApprovalMinutes", 60);
        number(IDC_COOLDOWN_SECONDS, "CooldownSeconds", 10);
        flag(IDC_REQUIRE_NAMED, "RequireNamedUsers", false);
        flag(IDC_REMOTE_SECURE, "RemoteSecureDesktop", true);
        policyNote();

        loading = false;
        setChanged(false);
      }

      bool onOk() override {
        HWND combo = GetDlgItem(handle, IDC_ACCESS_MODE);
        int m = SendMessage(combo, CB_GETCURSEL, 0, 0);
        if ((m >= 0) && (m <= (int)herald::access::Mode::RequireReject) &&
            !policySet("AccessMode"))
          regKey.setString("AccessMode",
                           herald::access::modeName((herald::access::Mode)m));

        saveNumber(IDC_ALLOW_SECONDS, "AllowSeconds", 3, 60);
        saveNumber(IDC_PROMPT_SECONDS, "PromptSeconds", 10, 120);
        saveNumber(IDC_APPROVAL_MINUTES, "ApprovalMinutes", 1, 24 * 60);
        saveNumber(IDC_COOLDOWN_SECONDS, "CooldownSeconds", 3, 600);
        saveFlag(IDC_REQUIRE_NAMED, "RequireNamedUsers");
        saveFlag(IDC_REMOTE_SECURE, "RemoteSecureDesktop");
        return true;
      }

    protected:
      static const char* modeLabel(int m) {
        static const char* labels[] = {
          _("Unattended PC: no questions, no popup"),
          _("Notify only"),
          _("Allow unless the local user refuses"),
          _("Require approval (view-only until then)"),
          _("Require approval (no access until then)")
        };
        return labels[m];
      }
    };

    class NotificationsPage : public PolicyPage {
    public:
      NotificationsPage(const RegKey& rk)
        : PolicyPage(rk, IDD_NOTIFICATIONS) {}

      void initDialog() override {
        loading = true;
        anyPolicy = false;

        banner();
        number(IDC_NOTIFY_SECONDS, "NotificationSeconds", 5);
        flag(IDC_ALLOW_RAISE, "AllowRaiseMode", true);
        flag(IDC_SHOW_ADD_CLIENT, "ShowAddNewClient", false);
        flag(IDC_BANNER_RESERVE, "BannerReserveSpace", false);

        std::string off;
        if (winvnc::indicatorDisabledByPolicy()) {
          off = _("Your organization has turned off the notification, the "
                  "banner and the blinking tray icon.");
          enableItem(IDC_SHOW_BANNER, false);
          enableItem(IDC_BANNER_RESERVE, false);
          enableItem(IDC_NOTIFY_SECONDS, false);
        }
        policyNote(off);

        loading = false;
        setChanged(false);
      }

      bool onOk() override {
        saveBanner();
        saveNumber(IDC_NOTIFY_SECONDS, "NotificationSeconds", 3, 10);
        saveFlag(IDC_ALLOW_RAISE, "AllowRaiseMode");
        saveFlag(IDC_SHOW_ADD_CLIENT, "ShowAddNewClient");
        saveFlag(IDC_BANNER_RESERVE, "BannerReserveSpace");
        return true;
      }

    protected:
      // One list for ShowBanner and BannerSize: Off, Small, Medium, Large
      void banner() {
        static const char* labels[] = {
          _("Off"), _("Small"), _("Medium"), _("Large")
        };
        HWND combo = GetDlgItem(handle, IDC_SHOW_BANNER);
        unsigned long v;
        bool byPolicy = winvnc::policyDword("ShowBanner", &v);
        bool on = byPolicy ? v != 0 : regKey.getBool("ShowBanner", true);
        winvnc::Notifier::BannerSize size;

        SendMessage(combo, CB_RESETCONTENT, 0, 0);
        for (const char* label : labels)
          SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)label);
        if (!winvnc::Notifier::parseBannerSize(
              regKey.getString("BannerSize", "Medium"), &size))
          size = winvnc::Notifier::BannerSize::Medium;
        SendMessage(combo, CB_SETCURSEL, on ? 1 + (int)size : 0, 0);
        lock(IDC_SHOW_BANNER, byPolicy);
      }

      void saveBanner() {
        static const char* names[] = {"Small", "Medium", "Large"};
        int i = SendMessage(GetDlgItem(handle, IDC_SHOW_BANNER),
                            CB_GETCURSEL, 0, 0);
        if ((i < 0) || (i > 3) || policySet("ShowBanner"))
          return;
        regKey.setBool("ShowBanner", i != 0);
        if (i != 0)
          regKey.setString("BannerSize", names[i - 1]);
      }
    };

  };

};

#endif
