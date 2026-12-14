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
#include <rfb_win32/MsgBox.h>
#include <rfb_win32/Registry.h>

#include <herald/Setup.h>

#include "ProfileDialog.h"
#include "../setup/WinSetup.h"

// Which settings the tool is editing: the service's (HKLM) or user mode's
extern HKEY configKey;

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

      bool onCommand(int id, int cmd) override {
        if (id == IDC_APPLY_PROFILE && cmd == BN_CLICKED) {
          applyProfile();
          return true;
        }
        if (id == IDC_EXPORT_INI && cmd == BN_CLICKED) {
          exportIni();
          return true;
        }
        return PolicyPage::onCommand(id, cmd);
      }

      // Sets the access mode and the ways to log in from a profile (D74),
      // as the installer would; passwords are left alone
      void applyProfile() {
        ProfileDialog dlg;
        if (!dlg.showDialog(handle))
          return;
        if (MsgBox(handle,
                   _("Apply this profile? It changes the access mode and "
                     "the ways to log in, and your other changes on these "
                     "pages are saved first."),
                   MB_ICONQUESTION | MB_YESNO) != IDYES)
          return;
        // What was typed in the pages first, then the profile over it
        if (propSheet)
          propSheet->commitPages();

        herald::setup::Plan plan;
        plan.profile = dlg.chosen;
        plan.settings = herald::setup::profileLayer(dlg.chosen).settings;
        plan.install["Mode"] = (configKey == HKEY_LOCAL_MACHINE) ? "Service"
                                                                  : "User";
        // Leave the autostart as it is
        plan.install["Autostart"] = "";
        hvsetup::RegistryStore store;
        hvsetup::WinEnvironment env;
        hvsetup::Options opt;
        opt.part = (configKey == HKEY_LOCAL_MACHINE) ? hvsetup::Part::Machine
                                                       : hvsetup::Part::User;
        hvsetup::Result r = hvsetup::apply(plan, store, env, opt);
        if (r.code != herald::setup::Ok) {
          MsgBox(handle, r.message.c_str(), MB_ICONERROR | MB_OK);
          return;
        }
        if (propSheet)
          propSheet->reInitPages();

        // Standard and Legacy need a password to log in with
        const char* more = "";
        if (dlg.chosen == herald::setup::Profile::Standard)
          more = _("\n\nStandard logs in with the HeraldVNC password or a "
                   "Windows account: set the password on the Security page "
                   "if there is none.");
        else if (dlg.chosen == herald::setup::Profile::Legacy)
          more = _("\n\nLegacy needs the classic 8-character password: set "
                   "it on the Security page if there is none.");
        std::string text = std::string(_("The profile was applied.")) + more;
        MsgBox(handle, text.c_str(), MB_ICONINFORMATION | MB_OK);
      }

      // The settings as an ini for another machine (no secrets)
      void exportIni() {
        OPENFILENAME ofn;
        char filename[MAX_PATH] = "heraldvnc-config.ini";
        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = handle;
        ofn.lpstrFile = filename;
        ofn.nMaxFile = sizeof(filename);
        ofn.lpstrFilter = "Settings (*.ini)\0*.ini\0All\0*.*\0";
        ofn.lpstrDefExt = "ini";
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
        if (!GetSaveFileName(&ofn))
          return;
        hvsetup::RegistryStore store;
        hvsetup::WinEnvironment env;
        herald::setup::Layer l = hvsetup::readSettings(
          store, configKey == HKEY_LOCAL_MACHINE ? hvsetup::Hive::Machine
                                                 : hvsetup::Hive::User);
        if (!env.writeFile(filename, herald::setup::exportIni(l)))
          MsgBox(handle, _("The file could not be written."),
                 MB_ICONERROR | MB_OK);
        else
          MsgBox(handle,
                 _("Saved. It holds no password; give the installer the "
                   "file with /CONFIG=, and the password separately."),
                 MB_ICONINFORMATION | MB_OK);
      }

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

        policyNote();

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
