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

#ifndef __VNCSERVER_WIN32_H__
#define __VNCSERVER_WIN32_H__

#include <time.h>

#include <condition_variable>
#include <map>
#include <mutex>
#include <string>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include <winsock2.h>
#include <network/TcpSocket.h>
#include <rfb/VNCServerST.h>
#include <rfb_win32/RegConfig.h>
#include <rfb_win32/SDisplay.h>
#include <rfb_win32/LaunchProcess.h>
#include <rfb_win32/SocketManager.h>

#include <core/Timer.h>

#include "AgentPipe.h"
#include "Notifier.h"
#include <winvnc/Shared.h>
#include "PromptWindow.h"
#include "ManagedListener.h"
#include "TrayServer.h"

namespace core {
    class Thread;
}

namespace winvnc {

  struct ListConnInfo;
  class STrayIconThread;

  class VNCServerWin32 : public TrayServer,
                         rfb::win32::QueryConnectionHandler,
                         rfb::win32::SocketManager::AddressChangeNotifier,
                         rfb::win32::RegConfig::Callback,
                         rfb::win32::EventHandler,
                         AgentServer::Handler,
                         Notifier::Handler,
                         PromptWindow::Handler {
  public:
    VNCServerWin32();
    virtual ~VNCServerWin32();

    // Run the server in the current thread
    int run();

    // Cause the run() call to return
    // THREAD-SAFE
    void stop() override;

    // Determine whether a viewer is active
    // THREAD-SAFE
    bool isServerInUse() const override {return isDesktopStarted;}

    // Connect out to the specified VNC viewer
    // THREAD-SAFE
    bool addNewClient(const char* client);

    // Disconnect all connected clients
    // THREAD-SAFE
    bool disconnectClients(const char* reason=nullptr) override;

    // Where to read the configuration settings from
    static const char* RegConfigPath;

    bool getClientsInfo(ListConnInfo* LCInfo) override;

    bool setClientsStatus(ListConnInfo* LCInfo) override;

    // TrayServer, for the tray of a server without the service (the
    // service's tray is in the agent)
    bool isService() const override { return false; }
    bool optionsDisabled() const override;
    bool closeDisabled() const override;
    bool addClientShown() const override;
    bool followInputDesktop() const override { return true; }
    agent::AccessState accessState() const override;
    void raiseMode(access::Mode mode) override;
    void giveControl(uint64_t id) override;
    void reverseConnect(const std::string& host) override;
    void launchTool(Tool tool) override;

  protected:
    // QueryConnectionHandler interface: every authenticated connection
    // goes through the access mode (AccessController)
    // CALLBACK IN VNCServerST "HOST" THREAD
    void queryConnection(rfb::SConnection* conn) override;
    bool decidesAccess() const override { return true; }
    void connectionClosed(rfb::SConnection* conn) override;

    // SocketManager::AddressChangeNotifier interface
    // Used to keep tray icon up to date
    void processAddressChange() override;

    // RegConfig::Callback interface
    // Called via the EventManager whenever RegConfig sees the registry change
    void regConfigChanged() override;

    // EventHandler interface
    // Used to perform queued commands
    void processEvent(HANDLE event) override;

    void getConnInfo(ListConnInfo * listConn);
    void setConnStatus(ListConnInfo* listConn);

    // AgentServer::Handler interface
    void agentConnected(int client) override;
    void agentMessage(int client, const Sender& from,
                      agent::MessageReader& msg) override;

    // The agent pipe and, with the service, the agent itself
    void checkAgent(core::Timer* t);
    void sendStatus(int client);
    void sendClients(int client);
    void launchAgent();
    // The watchdog (D47): the agent's process, whether we hear from it,
    // and what that means for remote users
    void watchAgent(HANDLE process);
    void agentExited();
    bool agentExpected();
    // check: also run checkAccess() (not from inside it)
    void updateIndicator(bool check = true);
    void sendHello(int client);

    // The connected remote users, for the notifications
    std::vector<Session> currentSessions();
    void checkSessions(core::Timer* t);
    void sendSessions(int client);
    Notifier::Settings notifierSettings();

    // Notifier::Handler interface (user mode, on the notifier's thread)
    void disconnectSession(uint64_t id) override;
    void disconnectAllSessions() override;
    void bannerCovered(const std::string& by, bool covered) override;

    // The access mode
    // These never fall back to something weaker than what was set: a
    // setting that can't be used gives the strictest value (and an
    // Event Log error)
    access::Config accessConfig();
    bool remoteSecureDesktop();
    void configError(const std::string& message);
    // The server's RSA-AES key, when RA2 is offered: made now if needed,
    // and its fingerprints logged and published for the settings tool,
    // so that people can check what a viewer shows them (D94)
    void publishKeyFingerprint();
    std::string publishedKey;
    access::Local detectLocal();
    void applyAccess(const std::vector<access::Action>& actions);
    void checkAccess();
    // The local user ends connections (toast, tray, Disconnect all): no
    // reconnect grace for them, and a cool-down
    void disconnectLocally(rfb::SConnection* conn, const char* reason);
    void disconnectAllLocally(const char* reason);
    void sendPrompts(int client);
    void sendAccess(int client);
    agent::AccessState currentAccess();
    void doRaiseMode(access::Mode mode);
    // PromptWindow::Handler interface (on the prompt's thread)
    void answerPrompt(uint64_t id, bool approve, int minutes) override;
    void promptBusy(const std::vector<uint64_t>& ids) override;

  protected:
    // Perform a particular internal function in the server thread
    // Connects to a listening viewer on a thread of its own
    void startReverseConnect(const std::string& host);
    // What a connection may do with control, and view-only (capped at
    // what it authenticated with)
    rfb::AccessRights fullRightsOf(rfb::SConnection* conn);
    rfb::AccessRights viewOnlyRightsOf(rfb::SConnection* conn);

    typedef enum {NoCommand, DisconnectClients, AddClient, SetClientsStatus, GetClientsInfo} Command;
    bool queueCommand(Command cmd, const void* data, int len, bool wait=true);
    Command command;
    const void* commandData;
    int commandDataLen;
    std::mutex commandLock;
    std::condition_variable commandSig;
    rfb::win32::Handle commandEvent;
    rfb::win32::Handle sessionEvent;

    // VNCServerWin32 Server-internal state
    rfb::win32::SDisplay desktop;
    rfb::VNCServerST vncServer;
    std::mutex runLock;
    DWORD thread_id;
    bool runServer;
    bool isDesktopStarted;
    rfb::win32::SocketManager sockMgr;
    rfb::win32::RegConfig config;

    ManagedListener rfbSock;
    STrayIconThread* trayIcon;
    std::string toolTip;

    AgentServer agentServer;
    core::MethodTimer<VNCServerWin32> agentTimer;
    rfb::win32::LaunchProcess agentProcess;
    // The tray's tools, started as the user
    rfb::win32::LaunchProcess settingsTool;
    uint64_t agentLaunchedAt;
    HANDLE watchedAgent;
    uint64_t agentHeardAt;
    int agentFailures;
    bool indicatorDownReported;
    core::MethodTimer<VNCServerWin32> sessionsTimer;
    std::vector<Session> sessions;
    // Without the service the notifications are in this process
    Notifier* notifier;

    // Reverse connections asked for over the pipe connect on their own
    // threads, so that a slow host doesn't hold up the server, and hand
    // the socket back through reverseEvent
    // Connections being made to listening viewers, at most a few at a
    // time; finished ones are joined when the next one starts
    struct ReverseAttempt {
      std::thread thread;
      std::shared_ptr<std::atomic<bool>> done;
    };
    std::vector<ReverseAttempt> reverseConnects;
    std::mutex reverseLock;
    std::vector<network::Socket*> reverseSockets;
    rfb::win32::Handle reverseEvent;

    access::Controller accessControl;
    access::Config accessCfg;
    access::Local localState;
    // What each connection's security type allows, for when it gets
    // control (view-only takes some of it away)
    std::map<uint64_t, rfb::AccessRights> fullRights;
    // When each connection got past its login, for the connections list
    std::map<uint64_t, time_t> connectedAt;
    std::vector<access::Prompt> prompts;
    // The prompt in this process: without the service on the user's
    // desktop, with it on the lock and logon screens
    PromptWindow* promptUi;
    // Answers from a PromptWindow, and the tray's requests, handed to
    // the server's thread
    struct Answer {
      enum { Prompt, Raise, Give } kind;
      uint64_t id; bool approve; int minutes; access::Mode mode;
    };
    std::mutex answersLock;
    std::vector<Answer> answers;
    // Prompts the local user is choosing in (the prompt's thread says so)
    std::vector<uint64_t> busyPrompts;
    rfb::win32::Handle answerEvent;
    // For the tray of a server without the service
    mutable std::mutex accessLock;
    agent::AccessState accessShown;
  };

};

#endif
