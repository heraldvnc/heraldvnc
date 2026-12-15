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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <string.h>

#include "resource.h"

#include <core/Logger_stdio.h>
#include <core/LogWriter.h>
#include <core/i18n.h>

#include <rfb_win32/Dialog.h>
#include <rfb_win32/RegConfig.h>
#include <rfb_win32/CurrentUser.h>
#include <rfb_win32/Win32Util.h>

#include "../setup/WinSetup.h"

using namespace core;
using namespace rfb;
using namespace rfb::win32;

static LogWriter vlog("main");


#include "Access.h"
#include "Authentication.h"
#include "Connections.h"
#include "Inputs.h"
#include "Legacy.h"
#include "Desktop.h"


const char* rfb::win32::AppName = "HeraldVNC Configuration";


#ifdef _DEBUG
BoolParameter captureDialogs("CaptureDialogs", "", false);
#endif

HKEY configKey = HKEY_CURRENT_USER;
bool configKeyChosen = false;
bool elevatedRelaunch = false;


// Whether the server is installed as a service: its settings are then the
// ones that matter
static bool serviceInstalled()
{
  SC_HANDLE scm, service;

  scm = OpenSCManager(nullptr, nullptr, SC_MANAGER_CONNECT);
  if (!scm)
    return false;
  service = OpenService(scm, "HeraldVNC", SERVICE_QUERY_STATUS);
  if (service)
    CloseServiceHandle(service);
  CloseServiceHandle(scm);
  return service != nullptr;
}

void
processParams(int argc, char* argv[]) {
  for (int i=1; i<argc; i++) {
    if (strcasecmp(argv[i], "-service") == 0) {
      configKey = HKEY_LOCAL_MACHINE;
      configKeyChosen = true;
    } else if (strcasecmp(argv[i], "-user") == 0) {
      configKey = HKEY_CURRENT_USER;
      configKeyChosen = true;
    } else if (strcasecmp(argv[i], "-elevated") == 0) {
      elevatedRelaunch = true;
    } else {
      int ret;

      ret = Configuration::handleParamArg(argc, argv, i);
      if (ret > 0) {
        i += ret - 1;
        continue;
      }
    }
  }
}


int WINAPI WinMain(HINSTANCE inst, HINSTANCE /*prev*/, char* /*cmdLine*/, int /*cmdShow*/) {

  // DLLs come from System32 or this program's folder, never from the
  // current folder or PATH
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 |
                           LOAD_LIBRARY_SEARCH_APPLICATION_DIR);

  // Configure debugging output
#ifdef _DEBUG
  AllocConsole();
  freopen("CONIN$","rb",stdin);
  freopen("CONOUT$","wb",stdout);
  freopen("CONOUT$","wb",stderr);
  setbuf(stderr, nullptr);
  initStdIOLoggers();
  logParams.setParam("*:stderr:100");
  vlog.info(_("Starting vncconfig applet"));
#endif

  // The installer's commands (-apply, -export, -hash): no window, and the
  // exit code says how it went
  {
    int exitCode = 0;
    if (hvsetup::runSetupCommand(__argc, __argv, &exitCode))
      return exitCode;
  }

  try {
    try {
      // Process command-line args
      int argc = __argc;
      char** argv = __argv;
      processParams(argc, argv);

      // Without -service or -user: the service's settings if it's
      // installed, or a change would silently do nothing
      if (!configKeyChosen && serviceInstalled())
        configKey = HKEY_LOCAL_MACHINE;

      // The service settings live in HKLM and need administrator
      // rights. We run as the logged on user, so ask for them through
      // UAC rather than relying on having been started as SYSTEM.
      if (configKey == HKEY_LOCAL_MACHINE && !isElevated() &&
          !elevatedRelaunch) {
        return relaunchElevated("-noconsole -elevated -service");
      }

      /* *** Required if we wish to use IP address control
      INITCOMMONCONTROLSEX icce;
      icce.dwSize = sizeof(icce);
      icce.dwICC = ICC_INTERNET_CLASSES;
      InitCommonControlsEx(&icce);
      */

      // Create the required configuration registry key
      RegKey rootKey;
      rootKey.createKey(configKey, "Software\\HeraldVNC\\Server");
  
      // Override whatever security it already had (NT only)
      bool warnOnChangePassword = false;
      try {
        AccessEntries access;
        Sid::Administrators adminSID;
        Sid::SYSTEM systemSID;
        access.addEntry(adminSID, KEY_ALL_ACCESS, GRANT_ACCESS);
        access.addEntry(systemSID, KEY_ALL_ACCESS, GRANT_ACCESS);
        UserSID userSID;
        if (configKey == HKEY_CURRENT_USER)
          access.addEntry(userSID, KEY_ALL_ACCESS, GRANT_ACCESS);
        AccessControlList acl(CreateACL(access));

        // Set the DACL, and don't allow the key to inherit its parent's DACL
        rootKey.setDACL(acl, false);
      } catch (core::win32_error& e) {
        // Something weird happens on NT 4.0 SP5 but I can't reproduce it on other
        // NT 4.0 service pack revisions.
        if (e.err == ERROR_INVALID_PARAMETER) {
          MsgBox(nullptr,
                 _("Windows reported an error trying to secure the VNC "
                   "server settings for this user. Your settings may "
                   "not be secure!"),
                 MB_ICONWARNING | MB_OK);
        } else if (e.err != ERROR_CALL_NOT_IMPLEMENTED &&
                   e.err != ERROR_NOT_LOGGED_ON) {
          // If the call is not implemented, ignore the error and continue
          throw;
        }
        warnOnChangePassword = true;
      }

      // Start a RegConfig thread, to load in existing settings
      RegConfigThread config;
      config.start(configKey, "Software\\HeraldVNC\\Server");

      // Build the dialog
      std::list<PropSheetPage*> pages;
      SecPage auth(rootKey, configKey); pages.push_back(&auth);
      auth.setWarnPasswdInsecure(warnOnChangePassword);
      AccessPage access(rootKey); pages.push_back(&access);
      NotificationsPage notifications(rootKey); pages.push_back(&notifications);
      ConnectionsPage conn(rootKey, configKey == HKEY_CURRENT_USER); pages.push_back(&conn);
      InputsPage inputs(rootKey); pages.push_back(&inputs);
      DisplayPage display(rootKey); pages.push_back(&display);

      // Load the default icon to use
      HICON icon = (HICON)LoadImage(inst, MAKEINTRESOURCE(IDI_ICON), IMAGE_ICON, 0, 0, LR_SHARED);

      // Create the PropertySheet handler
      const char* propSheetTitle = _("HeraldVNC Server settings (the "
                                     "service, for everyone)");
      if (configKey == HKEY_CURRENT_USER)
        propSheetTitle = _("HeraldVNC Server settings (only when you run "
                           "it yourself)");
      PropSheet sheet(inst, propSheetTitle, pages, icon);

#ifdef _DEBUG
      vlog.debug("Capture dialogs=%s", captureDialogs ? "true" : "false");
      sheet.showPropSheet(nullptr, true, false, captureDialogs);
#else
      sheet.showPropSheet(nullptr, true, false);
#endif
    } catch (core::win32_error& e) {
      switch (e.err) {
      case ERROR_ACCESS_DENIED:
        MsgBox(nullptr,
               _("You do not have sufficient access rights to run the "
                 "VNC Configuration applet"),
               MB_ICONSTOP | MB_OK);
        return 1;
      };
      throw;
    }

  } catch (std::exception& e) {
    MsgBox(nullptr, e.what(), MB_ICONEXCLAMATION | MB_OK);
    return 1;
  }

  return 0;
}
