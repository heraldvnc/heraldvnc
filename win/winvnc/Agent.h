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

// -=- Agent.h
//
// heraldvnc-server -agent: the service's tray icon and Control Panel,
// running as the signed-in user. The service's server starts it in the
// user's session and it talks to the server over the agent pipe. It
// holds no settings of its own and quits when the server goes away.

#ifndef __WINVNC_AGENT_H__
#define __WINVNC_AGENT_H__

#include <winsock2.h>

#include <deque>
#include <mutex>

#include <rfb_win32/Handle.h>

#include "AgentPipe.h"
#include "ListConnInfo.h"
#include "Notifier.h"
#include "PromptWindow.h"
#include "TrayServer.h"

namespace winvnc {

  class STrayIconThread;

  class Agent : public TrayServer, Notifier::Handler, PromptWindow::Handler {
  public:
    // channel: the end of the private channel the server handed us
    explicit Agent(HANDLE channel);
    ~Agent();

    // Runs until the server goes away; returns the exit code
    int run();

    // TrayServer interface, called on the tray's thread
    bool getClientsInfo(ListConnInfo* info) override;
    bool setClientsStatus(ListConnInfo* info) override;
    bool disconnectClients(const char* reason) override;
    bool isServerInUse() const override;
    void stop() override;
    bool isService() const override { return true; }
    bool optionsDisabled() const override;
    bool closeDisabled() const override;
    bool addClientShown() const override;
    bool followInputDesktop() const override { return false; }
    bool indicatorDisabled() const override;
    agent::AccessState accessState() const override;
    void raiseMode(access::Mode mode) override;
    void giveControl(uint64_t id) override;
    void reverseConnect(const std::string& host) override;
    void launchTool(Tool tool) override;

    // Notifier::Handler interface, on the notifier's thread
    void disconnectSession(uint64_t id) override;
    void disconnectAllSessions() override;
    void bannerCovered(const std::string& by, bool covered) override;

    // PromptWindow::Handler interface, on the prompt's thread
    void answerPrompt(uint64_t id, bool approve, int minutes) override;
    void promptBusy(const std::vector<uint64_t>& ids) override;

  private:
    void queue(agent::MessageWriter& msg);
    void handle(agent::MessageReader& msg);

    AgentClient pipe;
    HANDLE channel;
    STrayIconThread* tray;
    Notifier* notifier;
    PromptWindow* prompt;

    // Who is connected, for the notice (the agent's main thread only)
    std::vector<Session> shownSessions;
    int toastSeconds = 5;
    bool indicatorOff = false;

    // What the server last told us, and messages waiting to be sent
    mutable std::mutex lock;
    uint32_t policy;
    bool inUse;
    ListConnInfo clients;
    agent::AccessState access;
    std::deque<agent::MessageWriter> outgoing;
    rfb::win32::Handle outgoingEvent;
    bool quit;
  };

};

#endif
