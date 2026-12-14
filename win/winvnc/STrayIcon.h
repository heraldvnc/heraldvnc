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

#ifndef WINVNC_TRAYICON_H
#define WINVNC_TRAYICON_H

#include <mutex>
#include <thread>

#include <string>

#include <winsock2.h>
#include <windows.h>

#include "TrayServer.h"

#include <core/Configuration.h>

namespace winvnc {

  class STrayIconThread {
  public:
    STrayIconThread(TrayServer& sm, UINT inactiveIcon,
      UINT activeIcon, UINT dis_inactiveIcon, UINT dis_activeIcon,
      UINT blinkIcon, UINT menu);
    virtual ~STrayIconThread();

    void setToolTip(const char* text);

    // The tray's thread still answers (any thread)
    bool responsive();

    static core::BoolParameter disableOptions;
    static core::BoolParameter disableClose;
    static core::BoolParameter showAddClient;

    friend class STrayIcon;
  protected:
    void worker();

    std::mutex lock;
    DWORD thread_id;
    HWND windowHandle;
    std::string toolTip;
    TrayServer& server;
    UINT inactiveIcon;
    UINT activeIcon;
    UINT dis_inactiveIcon;
    UINT dis_activeIcon;
    UINT blinkIcon;
    UINT menu;
    bool runTrayIcon;

    // Must be last, as the thread starts running immediately and uses
    // the other members
    std::thread thread;
  };

};

#endif
