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
#ifndef WINVNCCONF_DESKTOP
#define WINVNCCONF_DESKTOP

#include <rfb_win32/Registry.h>
#include <rfb_win32/Dialog.h>
#include <rfb_win32/SDisplay.h>
#include <rfb_win32/WMPoller.h>
#include <rfb/ServerCore.h>

namespace rfb {

  namespace win32 {

    // How the screen is captured, and what happens to the desktop while
    // someone is connected and after the last one leaves
    class DisplayPage : public PropSheetPage {
    public:
      DisplayPage(const RegKey& rk)
        : PropSheetPage(GetModuleHandle(nullptr), MAKEINTRESOURCE(IDD_DESKTOP)), regKey(rk) {}
      void initDialog() override {
        setItemChecked(IDC_USEDXGI, rfb::win32::SDisplay::updateMethod == 3);
        setItemChecked(IDC_USEPOLLING, rfb::win32::SDisplay::updateMethod == 0);
        setItemChecked(IDC_USEHOOKS, (rfb::win32::SDisplay::updateMethod == 1));
        setItemChecked(IDC_POLLCONSOLES, rfb::win32::WMPoller::poll_console_windows);
        setItemChecked(IDC_CAPTUREBLT, rfb::win32::DeviceFrameBuffer::useCaptureBlt);

        bool disconnectLock = rfb::win32::SDisplay::disconnectAction == "Lock";
        bool disconnectLogoff = rfb::win32::SDisplay::disconnectAction == "Logoff";
        setItemChecked(IDC_DISCONNECT_LOGOFF, disconnectLogoff);
        setItemChecked(IDC_DISCONNECT_LOCK, disconnectLock);
        setItemChecked(IDC_DISCONNECT_NONE, !disconnectLock && !disconnectLogoff);
        setItemChecked(IDC_REMOVE_WALLPAPER, rfb::win32::SDisplay::removeWallpaper);
        setItemChecked(IDC_DISABLE_EFFECTS, rfb::win32::SDisplay::disableEffects);
        onCommand(IDC_USEHOOKS, 0);
      }
      bool onCommand(int id, int /*cmd*/) override {
        switch (id) {
        case IDC_USEDXGI:
        case IDC_USEPOLLING:
        case IDC_USEHOOKS:
        case IDC_POLLCONSOLES:
        case IDC_CAPTUREBLT:
        case IDC_DISCONNECT_LOGOFF:
        case IDC_DISCONNECT_LOCK:
        case IDC_DISCONNECT_NONE:
        case IDC_REMOVE_WALLPAPER:
        case IDC_DISABLE_EFFECTS:
          setChanged(isChanged());
          enableItem(IDC_POLLCONSOLES, isItemChecked(IDC_USEHOOKS));
          break;
        }
        return false;
      }
      bool onOk() override {
        if (isItemChecked(IDC_USEDXGI))
          regKey.setInt("UpdateMethod", 3);
        if (isItemChecked(IDC_USEPOLLING))
          regKey.setInt("UpdateMethod", 0);
        if (isItemChecked(IDC_USEHOOKS))
          regKey.setInt("UpdateMethod", 1);
        regKey.setBool("PollConsoleWindows", isItemChecked(IDC_POLLCONSOLES));
        regKey.setBool("UseCaptureBlt", isItemChecked(IDC_CAPTUREBLT));

        // *** LEGACY compatibility ***
        regKey.setBool("UseHooks", isItemChecked(IDC_USEHOOKS));

        const char* action = "None";
        if (isItemChecked(IDC_DISCONNECT_LOGOFF))
          action = "Logoff";
        else if (isItemChecked(IDC_DISCONNECT_LOCK))
          action = "Lock";
        regKey.setString("DisconnectAction", action);
        regKey.setBool("RemoveWallpaper", isItemChecked(IDC_REMOVE_WALLPAPER));
        regKey.setBool("DisableEffects", isItemChecked(IDC_DISABLE_EFFECTS));
        return true;
      }
    protected:
      bool isChanged() {
        bool disconnectLock = rfb::win32::SDisplay::disconnectAction == "Lock";
        bool disconnectLogoff = rfb::win32::SDisplay::disconnectAction == "Logoff";
        return ((rfb::win32::SDisplay::updateMethod == 3) != isItemChecked(IDC_USEDXGI)) ||
          ((rfb::win32::SDisplay::updateMethod == 0) != isItemChecked(IDC_USEPOLLING)) ||
          ((rfb::win32::SDisplay::updateMethod == 1) != isItemChecked(IDC_USEHOOKS)) ||
          (rfb::win32::WMPoller::poll_console_windows != isItemChecked(IDC_POLLCONSOLES)) ||
          (rfb::win32::DeviceFrameBuffer::useCaptureBlt != isItemChecked(IDC_CAPTUREBLT)) ||
          (disconnectLogoff != isItemChecked(IDC_DISCONNECT_LOGOFF)) ||
          (disconnectLock != isItemChecked(IDC_DISCONNECT_LOCK)) ||
          (isItemChecked(IDC_REMOVE_WALLPAPER) != rfb::win32::SDisplay::removeWallpaper) ||
          (isItemChecked(IDC_DISABLE_EFFECTS) != rfb::win32::SDisplay::disableEffects);
      }
      RegKey regKey;
    };

  };

};

#endif
