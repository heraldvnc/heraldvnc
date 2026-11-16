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

// -=- TrayServer.h
//
// What the tray icon and the Control Panel need from the server. Without
// a service the server itself provides it, in the same process; with the
// service the agent does, over the pipe to the SYSTEM server.

#ifndef __WINVNC_TRAY_SERVER_H__
#define __WINVNC_TRAY_SERVER_H__

#include <string>

#include <winvnc/AgentProtocol.h>

namespace winvnc {

  struct ListConnInfo;

  class TrayServer {
  public:
    virtual ~TrayServer() {}

    // All THREAD-SAFE
    virtual bool getClientsInfo(ListConnInfo* info) = 0;
    virtual bool setClientsStatus(ListConnInfo* info) = 0;
    virtual bool disconnectClients(const char* reason) = 0;
    virtual bool isServerInUse() const = 0;
    // Only without the service: the tray's Close stops the service
    // through UAC instead
    virtual void stop() = 0;

    // The service's tray, which lives in the agent
    virtual bool isService() const = 0;
    virtual bool optionsDisabled() const = 0;
    virtual bool closeDisabled() const = 0;
    // "Add new client" (connecting out) is in the menu
    virtual bool addClientShown() const = 0;
    // A SYSTEM tray follows the input desktop (Winlogon, UAC); the
    // agent's stays on the user's desktop
    virtual bool followInputDesktop() const = 0;
    // The organisation turned the indicator off (D20): the tray shows
    // that someone is connected, but doesn't blink
    virtual bool indicatorDisabled() const = 0;

    // The access mode for the tray's menu: the session's mode, a stricter
    // one if allowed (HV-APP-9), and users waiting for control (R10)
    virtual agent::AccessState accessState() const = 0;
    virtual void raiseMode(access::Mode mode) = 0;
    virtual void giveControl(uint64_t id) = 0;
    // Connect to a listening viewer, for the local user
    virtual void reverseConnect(const std::string& host) = 0;

    // Start one of the user's tools, as the user (never as the agent or
    // SYSTEM: anything needing more asks through UAC)
    enum class Tool { Settings };
    virtual void launchTool(Tool tool) = 0;
  };

};

#endif
