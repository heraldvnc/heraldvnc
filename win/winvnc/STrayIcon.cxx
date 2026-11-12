/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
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

// -=- WinVNC Version 4.0 Tray Icon implementation

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "STrayIcon.h"
#include "AddNewClientDialog.h"
#include "TrayVisibility.h"
#include "VNCServerService.h"
#include "resource.h"

#include <core/Configuration.h>
#include <core/LogWriter.h>
#include <core/i18n.h>
#include <core/string.h>

#include <rfb_win32/LaunchProcess.h>
#include <rfb_win32/TrayIcon.h>
#include <rfb_win32/AboutDialog.h>
#include <rfb_win32/MsgBox.h>
#include <rfb_win32/Service.h>
#include <rfb_win32/CurrentUser.h>

#include <wtsapi32.h>

#include "ControlPanel.h"

using namespace core;
using namespace rfb;
using namespace win32;
using namespace winvnc;

static LogWriter vlog("STrayIcon");

BoolParameter STrayIconThread::disableOptions(
  "DisableOptions",
  _("Disable the Options entry in the VNC server tray menu"), false);
BoolParameter STrayIconThread::disableClose(
  "DisableClose",
  _("Disable the Close entry in the VNC server tray menu"), false);

//
// -=- AboutDialog global values
//

const WORD rfb::win32::AboutDialog::DialogId = IDD_ABOUT;
const WORD rfb::win32::AboutDialog::Copyright = IDC_COPYRIGHT;
const WORD rfb::win32::AboutDialog::Version = IDC_VERSION;
const WORD rfb::win32::AboutDialog::BuildTime = IDC_BUILDTIME;
const WORD rfb::win32::AboutDialog::Description = IDC_DESCRIPTION;


//
// -=- Internal tray icon class
//

const UINT WM_SET_TOOLTIP = WM_USER + 1;

// Tray timers: poll the server state, and blink the icon while connected.
// 750 ms per frame stays well below three flashes a second.
const UINT_PTR TIMER_STATUS = 1;
const UINT_PTR TIMER_BLINK = 2;
const UINT BLINK_INTERVAL = 750;

// The tray menu's own items for the access mode (HV-APP-9) and for users
// waiting for control (R10)
const UINT ID_MODE_FIRST = 41000;
const UINT ID_GIVE_FIRST = 41100;
const size_t MaxGiveItems = 20;

static const char* modeLabel(winvnc::access::Mode mode) {
  switch (mode) {
  case winvnc::access::Mode::Unattended:
    return _("Unattended (no questions)");
  case winvnc::access::Mode::NotifyOnly:
    return _("Notify only");
  case winvnc::access::Mode::AllowUnlessRefused:
    return _("Allow unless I refuse");
  case winvnc::access::Mode::RequireViewOnly:
    return _("Ask me first (view-only until then)");
  case winvnc::access::Mode::RequireReject:
    return _("Ask me first (no access until then)");
  }
  return "";
}

namespace winvnc {

// Starts the process as the user logged on in this session. In service
// mode we are SYSTEM, so we must never hand the child our own token:
// it runs with the user's, and anything needing more must ask through
// UAC. If we can't get the user's token we do nothing.
static void launchAsUser(LaunchProcess& proc) {
  try {
    // The agent, and a server without the service, already are the user
    if (!isServiceProcess()) {
      proc.start(INVALID_HANDLE_VALUE);
      return;
    }

    DWORD session;
    HANDLE token = nullptr;

    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
        !WTSQueryUserToken(session, &token) ||
        token == nullptr || token == INVALID_HANDLE_VALUE)
      throw core::win32_error(_("Unable to find the logged on user"),
                              GetLastError());

    try {
      proc.start(token);
    } catch (...) {
      CloseHandle(token);
      throw;
    }
    CloseHandle(token);
  } catch (std::exception& e) {
    MsgBox(nullptr, e.what(), MB_ICONERROR | MB_OK);
  }
}

class STrayIcon : public TrayIcon {
public:
  STrayIcon(STrayIconThread& t) :
    vncConfig("heraldvnc-config.exe", t.server.isService() ? "-noconsole -service" : "-noconsole"),
    vncStop("heraldvnc-server.exe", "-noconsole -stop"), thread(t) {

    SetTimer(getHandle(), TIMER_STATUS, 3000, nullptr);
    SetTimer(getHandle(), TIMER_BLINK, BLINK_INTERVAL, nullptr);
    PostMessage(getHandle(), WM_TIMER, TIMER_STATUS, 0);
    PostMessage(getHandle(), WM_SET_TOOLTIP, 0, 0);
    CPanel = new ControlPanel(getHandle());
  }

  LRESULT processMessage(UINT msg, WPARAM wParam, LPARAM lParam) override {
    switch(msg) {

    case WM_USER:
      {
        bool userKnown = !isServiceProcess() ||
                         CurrentUserToken().canImpersonate();
        bool allowOptions = !thread.server.optionsDisabled() && userKnown;
        bool allowClose = !thread.server.closeDisabled() && userKnown;

        switch (lParam) {
        case WM_LBUTTONDBLCLK:
          SendMessage(getHandle(), WM_COMMAND, ID_CONTR0L_PANEL, 0);
          break;
        case WM_RBUTTONUP:
          HMENU menu = LoadMenu(GetModuleHandle(nullptr), MAKEINTRESOURCE(thread.menu));
          HMENU trayMenu = GetSubMenu(menu, 0);


          // Default item is Options, if available, or About if not
          SetMenuDefaultItem(trayMenu, ID_CONTR0L_PANEL, FALSE);
          
          // Enable/disable options as required
          EnableMenuItem(trayMenu, ID_OPTIONS, (!allowOptions ? MF_GRAYED : MF_ENABLED) | MF_BYCOMMAND);
          EnableMenuItem(trayMenu, ID_CONNECT, (!userKnown ? MF_GRAYED : MF_ENABLED) | MF_BYCOMMAND);
          EnableMenuItem(trayMenu, ID_CLOSE, (!allowClose ? MF_GRAYED : MF_ENABLED) | MF_BYCOMMAND);

          thread.server.getClientsInfo(&LCInfo);
          CheckMenuItem(trayMenu, ID_DISABLE_NEW_CLIENTS, (LCInfo.getDisable() ? MF_CHECKED : MF_UNCHECKED) | MF_BYCOMMAND);

          // At the top: who may get control, and who waits for it
          access = thread.server.accessState();
          UINT item = 0;
          for (size_t i = 0; (i < access.waiting.size()) && (i < MaxGiveItems); i++) {
            const access::Identity& who = access.waiting[i].second;
            std::string text = format(_("Give control to %s at %s"),
                                      who.user.empty() ? _("Unknown Remote User") : who.user.c_str(),
                                      who.address.c_str());
            InsertMenu(trayMenu, item++, MF_BYPOSITION | MF_STRING,
                       ID_GIVE_FIRST + i, text.c_str());
          }
          HMENU modes = CreatePopupMenu();
          for (int m = (int)access.admin; m <= (int)access::Mode::RequireReject; m++) {
            UINT flags = MF_STRING;
            if (m == (int)access.session)
              flags |= MF_CHECKED;
            if (!access.allowRaise)
              flags |= MF_GRAYED;
            AppendMenu(modes, flags, ID_MODE_FIRST + m, modeLabel((access::Mode)m));
          }
          InsertMenu(trayMenu, item++, MF_BYPOSITION | MF_POPUP, (UINT_PTR)modes,
                     _("Remote access for this session"));
          InsertMenu(trayMenu, item++, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);

          // SetForegroundWindow is required, otherwise Windows ignores the
          // TrackPopupMenu because the window isn't the foreground one, on
          // some older Windows versions...
          SetForegroundWindow(getHandle());

          // Display the menu
          POINT pos;
          GetCursorPos(&pos);
          TrackPopupMenu(trayMenu, 0, pos.x, pos.y, 0, getHandle(), nullptr);

          break;
		} 
        return 0;
      }
    
      // Handle tray icon menu commands
    case WM_COMMAND:
      switch (LOWORD(wParam)) {
      case ID_CONTR0L_PANEL:
        CPanel->showDialog();
        break;
      case ID_DISABLE_NEW_CLIENTS:
        {
          thread.server.getClientsInfo(&LCInfo);
          LCInfo.setDisable(!LCInfo.getDisable());
          thread.server.setClientsStatus(&LCInfo);
          CPanel->UpdateListView(&LCInfo);
        }
        break;
      case ID_OPTIONS:
        launchAsUser(vncConfig);
        break;
      case ID_CONNECT:
        {
          // Asked here and sent by us, not by a separate -connect
          // process: the command pipe doesn't take connections from
          // the user (D46)
          AddNewClientDialog dialog;
          if (dialog.showDialog()) {
            std::string host = dialog.getHostName();
            if (!host.empty())
              thread.server.reverseConnect(host);
          }
        }
        break;
      case ID_DISCONNECT:
        thread.server.disconnectClients("tray menu disconnect");
        break;
      case ID_CLOSE:
        if (MsgBox(nullptr, _("Are you sure you want to close the server?"),
                   MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) == IDYES) {
          if (thread.server.isService()) {
            // Stopping the service needs administrator rights, which
            // the stop process asks for through UAC
            launchAsUser(vncStop);
            // Don't wait for it when we're torn down: the service
            // stopping is exactly what ends us
            vncStop.detach();
          } else {
            thread.server.stop();
          }
        }
        break;
      case ID_ABOUT:
        AboutDialog::instance.showDialog();
        break;
      default:
        {
          UINT id = LOWORD(wParam);
          if ((id >= ID_MODE_FIRST) && (id <= ID_MODE_FIRST + (UINT)access::Mode::RequireReject))
            thread.server.raiseMode((access::Mode)(id - ID_MODE_FIRST));
          else if ((id >= ID_GIVE_FIRST) && (id < ID_GIVE_FIRST + MaxGiveItems) &&
                   (id - ID_GIVE_FIRST < access.waiting.size()))
            thread.server.giveControl(access.waiting[id - ID_GIVE_FIRST].first);
        }
        break;
      }
      return 0;

      // Commands from our own Control Panel. They carry no data: the
      // panel's state lives in this process
    case WM_CPANEL_COMMAND:
      switch (wParam) {
      case ControlPanel::DisconnectAll:
        thread.server.disconnectClients(_("Disconnected by the local user"));
        break;
      case ControlPanel::SetStatus:
        thread.server.setClientsStatus(&CPanel->ListConnStatus);
        /* fall through */
      case ControlPanel::Refresh:
        thread.server.getClientsInfo(&LCInfo);
        CPanel->UpdateListView(&LCInfo);
        break;
      }
      return 0;

    case WM_CLOSE:
      PostQuitMessage(0);
      break;

    case WM_TIMER:
      if (wParam == TIMER_BLINK) {
        // While anyone is connected, alternate with the dim frame
        if (inUse && !thread.server.indicatorDisabled()) {
          blinkOn = !blinkOn;
          setIcon(currentIcon());
        }
        return 0;
      }

      if (thread.server.followInputDesktop() &&
          rfb::win32::desktopChangeRequired()) {
        SendMessage(getHandle(), WM_CLOSE, 0, 0);
        return 0;
      }

      thread.server.getClientsInfo(&LCInfo);
      CPanel->UpdateListView(&LCInfo);

      inUse = thread.server.isServerInUse();
      if (!inUse)
        blinkOn = false;
      setIcon(currentIcon());
      // On the taskbar, not hidden in the overflow, while anyone is
      // connected (D53)
      visibility.update(inUse && !thread.server.indicatorDisabled());

      return 0;

    case WM_SET_TOOLTIP:
      {
        const std::lock_guard<std::mutex> a(thread.lock);
        if (!thread.toolTip.empty())
          setToolTip(thread.toolTip.c_str());
      }
      return 0;

    }

    return TrayIcon::processMessage(msg, wParam, lParam);
  }

protected:
  UINT currentIcon() {
    if (inUse && blinkOn)
      return thread.blinkIcon;
    if (inUse)
      return !LCInfo.getDisable() ? thread.activeIcon : thread.dis_activeIcon;
    return !LCInfo.getDisable() ? thread.inactiveIcon : thread.dis_inactiveIcon;
  }

  LaunchProcess vncConfig;
  LaunchProcess vncStop;
  STrayIconThread& thread;
  ControlPanel * CPanel;
  ListConnInfo LCInfo;
  // What the menu showed, so that its items mean what they said
  agent::AccessState access;
  bool inUse = false;
  bool blinkOn = false;
  TrayVisibility visibility;
};


STrayIconThread::STrayIconThread(TrayServer& sm, UINT inactiveIcon_, UINT activeIcon_, 
                                 UINT dis_inactiveIcon_, UINT dis_activeIcon_,
                                 UINT blinkIcon_, UINT menu_)
: thread_id(-1), windowHandle(nullptr), server(sm),
  inactiveIcon(inactiveIcon_), activeIcon(activeIcon_),
  dis_inactiveIcon(dis_inactiveIcon_), dis_activeIcon(dis_activeIcon_),
  blinkIcon(blinkIcon_), menu(menu_), runTrayIcon(true),
  thread(&STrayIconThread::worker, this) {
  while (thread_id == (DWORD)-1)
    Sleep(0);
}

STrayIconThread::~STrayIconThread() {
  runTrayIcon = false;
  PostThreadMessage(thread_id, WM_QUIT, 0, 0);
  thread.join();
}

void STrayIconThread::worker() {
  thread_id = GetCurrentThreadId();
  while (runTrayIcon) {
    if (server.followInputDesktop() &&
        rfb::win32::desktopChangeRequired() &&
        !rfb::win32::changeDesktop())
      Sleep(2000);

    STrayIcon icon(*this);
    windowHandle = icon.getHandle();

    MSG msg;
    while (runTrayIcon && ::GetMessage(&msg, nullptr, 0, 0) > 0) {
      TranslateMessage(&msg);
      DispatchMessage(&msg);
    }

    windowHandle = nullptr;
  }
}

void STrayIconThread::setToolTip(const char* text) {
  if (!windowHandle) return;
  const std::lock_guard<std::mutex> a(lock);
  toolTip = text;
  PostMessage(windowHandle, WM_SET_TOOLTIP, 0, 0);
}

}

