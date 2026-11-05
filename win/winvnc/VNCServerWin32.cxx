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

// -=- WinVNC Version 4.0 Main Routine

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "VNCServerWin32.h"
#include "resource.h"
#include "ListConnInfo.h"
#include "STrayIcon.h"
#include "Policy.h"

#include <core/LogWriter.h>
#include <core/i18n.h>

#include <network/TcpSocket.h>

#include <rfb_win32/ComputerName.h>
#include <rfb_win32/CurrentUser.h>
#include <rfb_win32/Service.h>

#include <rfb/SConnection.h>

#include <wtsapi32.h>

using namespace core;
using namespace rfb;
using namespace win32;
using namespace winvnc;
using namespace network;

static LogWriter vlog("VNCServerWin32");


const char* winvnc::VNCServerWin32::RegConfigPath = "Software\\HeraldVNC\\Server";


static IntParameter port_number("PortNumber",
  _("TCP port to listen for RFB protocol"),
  5900, 0, 65535);
static StringParameter hosts("Hosts",
  _("Filter describing which hosts are allowed access to this server"),
  "+");
static BoolParameter localHost("LocalHost",
  _("Only allow connections from localhost"),
  false);
static BoolParameter queryOnlyIfLoggedOn("QueryOnlyIfLoggedOn",
  _("Only prompt for a local user to accept incoming connections if there is a user logged on"),
  false);
static BoolParameter showTrayIcon("ShowTrayIcon",
  _("Show the configuration applet in the system tray"), true);

static BoolParameter showBanner("ShowBanner",
  _("Show a banner across the top of every monitor while anyone is "
    "connected"), true);
static IntParameter notificationSeconds("NotificationSeconds",
  _("How long the notification shows when someone connects, in seconds"),
  5, 3, 10);

// How often to look at who is connected, for the notifications
static const int SessionsCheckInterval = 250;

// How often to look for a change of signed-in user, and a dead agent
static const int AgentCheckInterval = 2000;
// Don't start the agent again sooner than this after the last start
static const uint64_t AgentRestartDelay = 10000;

// The user the agent pipe is for: the signed-in user of our session with
// the service, ourselves otherwise. Empty if nobody is signed in.
static std::vector<uint8_t> currentUser()
{
  std::vector<uint8_t> sid;
  DWORD session;
  HANDLE token;

  if (!isServiceProcess()) {
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
      return {};
  } else {
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
        !WTSQueryUserToken(session, &token))
      return {};
  }
  sid = tokenUserSid(token);
  CloseHandle(token);
  return sid;
}


VNCServerWin32::VNCServerWin32()
  : command(NoCommand),
    commandEvent(CreateEvent(nullptr, TRUE, FALSE, nullptr)),
    sessionEvent(isServiceProcess() ?
      CreateEvent(nullptr, FALSE, FALSE, "Global\\SessionEventHeraldVNC") : nullptr),
    vncServer(ComputerName().buf, &desktop),
    thread_id(-1), runServer(false), isDesktopStarted(false),
    config(&sockMgr), rfbSock(&sockMgr), trayIcon(nullptr),
    agentServer(&sockMgr, this),
    agentTimer(this, &VNCServerWin32::checkAgent),
    // The agent reads no settings; errors and connections go to its log
    agentProcess("heraldvnc-server.exe", "-noconsole -agent Log=*:file:30"),
    agentLaunchedAt(0),
    sessionsTimer(this, &VNCServerWin32::checkSessions),
    notifier(nullptr),
    reverseEvent(CreateEvent(nullptr, TRUE, FALSE, nullptr)),
    queryConnectDialog(nullptr)
{
  // Initialise the desktop
  desktop.setStatusLocation(&isDesktopStarted);
  desktop.setQueryConnectionHandler(this);

  // Register the desktop's event to be handled
  sockMgr.addEvent(desktop.getUpdateEvent(), &desktop);
  sockMgr.addEvent(desktop.getTerminateEvent(), this);

  // Register the queued command event to be handled
  sockMgr.addEvent(commandEvent, this);
  sockMgr.addEvent(reverseEvent, this);
  if (sessionEvent)
    sockMgr.addEvent(sessionEvent, this);
}

VNCServerWin32::~VNCServerWin32() {
  delete trayIcon;
  delete notifier;

  // The agent quits by itself once the pipe is gone
  agentServer.stop();
  agentProcess.detach();

  for (std::thread& t : reverseConnects)
    t.join();
  for (network::Socket* s : reverseSockets)
    delete s;

  // Stop the SDisplay from updating our state
  desktop.setStatusLocation(nullptr);

  // Join the Accept/Reject dialog thread
  if (queryConnectDialog)
    delete queryConnectDialog;
}


void VNCServerWin32::processAddressChange() {
  // Tool-tip prefix depends on server mode
  const char* prefix = _("HeraldVNC Server (user):");
  if (isServiceProcess())
    prefix = _("HeraldVNC Server (service):");

  // Fetch the list of addresses
  std::list<std::string> addrs;
  if (rfbSock.isListening())
    addrs = TcpListener::getMyAddresses();
  else
    addrs.push_front(_("Not accepting connections"));

  // Build the new tip
  std::list<std::string>::iterator i, next_i;
  toolTip = prefix;
  for (i=addrs.begin(); i!= addrs.end(); i=next_i) {
    next_i = i; next_i ++;
    toolTip += *i;
    if (next_i != addrs.end())
      toolTip += ",";
  }
  
  // Pass the new tip to the tray icon, wherever it is
  vlog.info(_("Refreshing system tray icon"));
  if (trayIcon)
    trayIcon->setToolTip(toolTip.c_str());
  sendStatus(-1);
}

void VNCServerWin32::regConfigChanged() {
  // -=- Make sure we're listening on the right ports.
  rfbSock.setServer(&vncServer);
  rfbSock.setPort(port_number, localHost);

  // -=- Update the TCP address filter for both ports, if open.
  rfbSock.setFilter(hosts);

  // -=- Update the tray icon tooltip text with IP addresses
  processAddressChange();

  // -=- The notification settings may have changed too
  if (notifier)
    notifier->setSettings(notifierSettings());
  sendHello(-1);
}


int VNCServerWin32::run() {
  {
    const std::lock_guard<std::mutex> a(runLock);
    thread_id = GetCurrentThreadId();
    runServer = true;
  }

  // - Without the service, the notifications are ours to show
  if (!isServiceProcess()) {
    notifier = new Notifier(this);
    notifier->setSettings(notifierSettings());
  }

  // - Create the tray icon (if possible). The service's tray is in
  //   the agent, which runs as the signed-in user.
  if (showTrayIcon && !isServiceProcess())
	  trayIcon = new STrayIconThread(*this, IDI_ICON, IDI_CONNECTED,
                                 IDI_ICON_DISABLE, IDI_CONNECTED_DISABLE,
                                 IDI_CONNECTED_BLINK, IDR_TRAY);

  // - Register for notification of configuration changes
  config.setCallback(this);
  if (isServiceProcess())
    config.setKey(HKEY_LOCAL_MACHINE, RegConfigPath);
  else
    config.setKey(HKEY_CURRENT_USER, RegConfigPath);

  // - Set the address-changed handler for the RFB socket
  rfbSock.setAddressChangeNotifier(this);

  // - Open the pipe for the agent and the -connect/-disconnect commands
  checkAgent(nullptr);
  sessionsTimer.start(SessionsCheckInterval);

  int result = 0;
  try {
    vlog.debug("Entering message loop");

    // - Run the server until we're told to quit
    MSG msg;
    while (runServer) {
      result = sockMgr.getMessage(&msg, nullptr, 0, 0);
      if (result < 0)
        throw core::win32_error("getMessage", GetLastError());
      if (!isServiceProcess() && (result == 0))
        break;
      TranslateMessage(&msg);
      DispatchMessage(&msg);
    }

    vlog.debug("Server exited cleanly");
  } catch (core::win32_error &s) {
    vlog.error("%s", s.what());
    result = s.err;
  } catch (std::exception &e) {
    vlog.error("%s", e.what());
  }

  {
    const std::lock_guard<std::mutex> a(runLock);
    runServer = false;
    thread_id = (DWORD)-1;
  }

  return result;
}

void VNCServerWin32::stop() {
  const std::lock_guard<std::mutex> a(runLock);
  runServer = false;
  if (thread_id != (DWORD)-1)
    PostThreadMessage(thread_id, WM_QUIT, 0, 0);
}


bool VNCServerWin32::disconnectClients(const char* reason) {
  return queueCommand(DisconnectClients, reason, 0);
}

bool VNCServerWin32::addNewClient(const char* client) {
  TcpSocket* sock = nullptr;
  try {
    std::string hostname;
    int port;
    getHostAndPort(client, &hostname, &port, 5500);
    vlog.error("port=%d", port);
    sock = new TcpSocket(hostname.c_str(), port);
    if (queueCommand(AddClient, sock, 0))
      return true;
    delete sock;
  } catch (...) {
    delete sock;
  }
  return false;
}

bool VNCServerWin32::optionsDisabled() const {
  return STrayIconThread::disableOptions;
}

bool VNCServerWin32::closeDisabled() const {
  return STrayIconThread::disableClose;
}

bool VNCServerWin32::indicatorDisabled() const {
  return indicatorDisabledByPolicy();
}

bool VNCServerWin32::getClientsInfo(ListConnInfo* LCInfo) {
  return queueCommand(GetClientsInfo, LCInfo, 0);
}

bool VNCServerWin32::setClientsStatus(ListConnInfo* LCInfo) {
  return queueCommand(SetClientsStatus, LCInfo, 0);
}

void VNCServerWin32::queryConnection(rfb::SConnection* conn)
{
  if (queryOnlyIfLoggedOn && CurrentUserToken().noUserLoggedOn()) {
    vncServer.approveConnection(conn, true, nullptr);
    return;
  }
  if (queryConnectDialog) {
    vncServer.approveConnection(conn, false, _("Another connection is currently being queried."));
    return;
  }
  queryConnectDialog = new QueryConnectDialog(conn, this);
  queryConnectDialog->startDialog();
}

void VNCServerWin32::queryConnectionComplete() {
  queueCommand(QueryConnectionComplete, nullptr, 0, false);
}


bool VNCServerWin32::queueCommand(Command cmd, const void* data, int len, bool wait) {
  std::unique_lock<std::mutex> lock(commandLock);
  while (command != NoCommand)
    commandSig.wait(lock);
  command = cmd;
  commandData = data;
  commandDataLen = len;
  SetEvent(commandEvent);
  if (wait) {
    while (command != NoCommand)
      commandSig.wait(lock);
    commandSig.notify_one();
  }
  return true;
}

void VNCServerWin32::processEvent(HANDLE event_) {
  ResetEvent(event_);

  if (event_ == commandEvent.h) {
    // If there is no command queued then return immediately
    {
      const std::lock_guard<std::mutex> a(commandLock);
      if (command == NoCommand)
        return;
    }

    // Perform the required command
    switch (command) {

    case DisconnectClients:
      // Disconnect all currently active VNC viewers
      vncServer.closeClients((const char*)commandData);
      break;

    case AddClient:
      // Make a reverse connection to a VNC viewer
      sockMgr.addSocket((network::Socket*)commandData, &vncServer);
      break;
  case GetClientsInfo:
    getConnInfo((ListConnInfo*)commandData);
    break;
  case SetClientsStatus:
    setConnStatus((ListConnInfo*)commandData);
    break;

    case QueryConnectionComplete:
      // The Accept/Reject dialog has completed
      // Get the result, then clean it up
      vncServer.approveConnection(queryConnectDialog->getConn(),
                                  queryConnectDialog->isAccepted(),
                                  _("Connection rejected by local user"));
      delete queryConnectDialog;
      queryConnectDialog = nullptr;
      break;

    default:
      vlog.error(_("Unknown command %d queued"), command);
    };

    // Clear the command and signal completion
    {
      std::unique_lock<std::mutex> lock(commandLock);
      command = NoCommand;
      commandSig.notify_one();
    }
  } else if (event_ == reverseEvent.h) {
    // Reverse connections that came through the agent pipe
    std::vector<network::Socket*> socks;
    {
      const std::lock_guard<std::mutex> a(reverseLock);
      socks.swap(reverseSockets);
    }
    for (network::Socket* s : socks)
      sockMgr.addSocket(s, &vncServer);
  } else if ((event_ == sessionEvent.h) ||
             (event_ == desktop.getTerminateEvent())) {
    stop();
  }
}

void VNCServerWin32::checkAgent(core::Timer* /*t*/)
{
  std::vector<uint8_t> user = currentUser();

  // Someone signed in or out: only the new user may use the pipe, and
  // the old user's agent loses its connection and quits
  if (!agentServer.isRunning() || (user != agentServer.user())) {
    // Keeps trying (whoever has the name may let go); AgentServer
    // reports a failure once
    agentServer.start(user);
  }

  if (isServiceProcess() && showTrayIcon && !user.empty() &&
      agentServer.isRunning())
    launchAgent();

  agentTimer.start(AgentCheckInterval);
}

void VNCServerWin32::launchAgent()
{
  DWORD session;
  HANDLE token;
  uint64_t now;

  // Still running?
  if (agentProcess.procInfo.hProcess &&
      (WaitForSingleObject(agentProcess.procInfo.hProcess, 0) ==
       WAIT_TIMEOUT))
    return;

  now = GetTickCount64();
  if (agentLaunchedAt && (now - agentLaunchedAt) < AgentRestartDelay)
    return;
  agentLaunchedAt = now;

  if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
      !WTSQueryUserToken(session, &token)) {
    vlog.error(_("Unable to start the agent: no signed-in user (%lu)"),
               GetLastError());
    return;
  }

  try {
    // On the user's own desktop, whatever is showing right now
    agentProcess.desktop = "WinSta0\\Default";
    agentProcess.waitForIdle = false;
    agentProcess.start(token);
    vlog.info(_("Started the agent for the signed-in user"));
  } catch (std::exception& e) {
    vlog.error(_("Unable to start the agent: %s"), e.what());
  }
  CloseHandle(token);
}

void VNCServerWin32::agentConnected(int client)
{
  sendHello(client);
  sendStatus(client);
  sendClients(client);
  sendSessions(client);
}

void VNCServerWin32::sendHello(int client)
{
  uint32_t policy = 0;

  if (STrayIconThread::disableOptions)
    policy |= agent::PolicyDisableOptions;
  if (STrayIconThread::disableClose)
    policy |= agent::PolicyDisableClose;
  if (isServiceProcess())
    policy |= agent::PolicyService;
  if (indicatorDisabledByPolicy())
    policy |= agent::PolicyIndicatorOff;

  agent::MessageWriter hello(agent::MsgHello);
  hello.u16(agent::ProtocolVersion);
  hello.u32(policy);
  hello.u8(notificationSeconds);
  hello.u8(showBanner);
  agentServer.send(client, hello);
}

Notifier::Settings VNCServerWin32::notifierSettings()
{
  Notifier::Settings s;
  s.toastSeconds = notificationSeconds;
  s.banner = showBanner;
  s.indicatorOff = indicatorDisabledByPolicy();
  return s;
}

std::vector<Session> VNCServerWin32::currentSessions()
{
  std::list<network::Socket*> sockets;
  std::vector<Session> result;

  vncServer.getSockets(&sockets);
  for (network::Socket* sock : sockets) {
    rfb::SConnection* conn = vncServer.getConnection(sock);
    if (!conn || !conn->authenticated())
      continue;
    result.push_back({(uint64_t)(uintptr_t)sock, conn->getUserName(),
                      sock->getPeerAddress(),
                      conn->accessCheck(rfb::AccessPtrEvents |
                                        rfb::AccessKeyEvents)});
  }
  return result;
}

void VNCServerWin32::checkSessions(core::Timer* /*t*/)
{
  std::vector<Session> now = currentSessions();

  if (now != sessions) {
    sessions = now;
    sendSessions(-1);
    if (notifier)
      notifier->update(sessions);
  }

  sessionsTimer.start(SessionsCheckInterval);
}

void VNCServerWin32::sendSessions(int client)
{
  agent::MessageWriter msg(agent::MsgSessions);
  agent::writeSessions(msg, sessions);
  agentServer.send(client, msg);
}

void VNCServerWin32::disconnectSession(uint64_t id)
{
  ListConnInfo info, current;

  getClientsInfo(&current);
  info.setDisable(current.getDisable());
  info.addInfo((void*)(uintptr_t)id, "", agent::ClientDisconnect);
  vlog.info(_("Disconnecting a client for the local user"));
  setClientsStatus(&info);
}

void VNCServerWin32::disconnectAllSessions()
{
  disconnectClients(_("Disconnected by the local user"));
}

void VNCServerWin32::sendStatus(int client)
{
  bool acceptNew = true;

  try {
    acceptNew = !sockMgr.getDisable(&vncServer);
  } catch (std::exception&) {
    // Not listening at the moment
  }

  agent::MessageWriter msg(agent::MsgStatus);
  msg.u8(isDesktopStarted);
  msg.u8(acceptNew);
  msg.str(toolTip);
  agentServer.send(client, msg);
}

void VNCServerWin32::sendClients(int client)
{
  ListConnInfo info;
  std::vector<agent::ClientEntry> entries;

  try {
    getConnInfo(&info);
  } catch (std::exception& e) {
    vlog.error("%s", e.what());
  }

  if (!info.Empty()) {
    for (info.iBegin(); !info.iEnd(); info.iNext()) {
      const char* text[2];
      info.iGetCharInfo(text);
      entries.push_back({(uint64_t)(uintptr_t)info.iGetConn(), text[0],
                         (uint8_t)info.iGetStatus()});
    }
  }

  agent::MessageWriter msg(agent::MsgClients);
  agent::writeClients(msg, !info.getDisable(), entries, true);
  agentServer.send(client, msg);
}

void VNCServerWin32::agentMessage(int client, agent::MessageReader& msg)
{
  switch (msg.type()) {
  case agent::MsgRefresh:
    if (!msg.complete())
      break;
    sendStatus(client);
    sendClients(client);
    return;

  case agent::MsgDisconnectAll:
    if (!msg.complete())
      break;
    vlog.info(_("Disconnecting all clients for the local user"));
    vncServer.closeClients(_("Disconnected by the local user"));
    return;

  case agent::MsgSetClients:
    {
      bool acceptNew;
      std::vector<agent::ClientEntry> entries;
      ListConnInfo info;

      if (!agent::readClients(msg, &acceptNew, &entries, false))
        break;
      // The ids are only ever compared with our own sockets
      info.setDisable(!acceptNew);
      for (const agent::ClientEntry& e : entries)
        info.addInfo((void*)(uintptr_t)e.id, "", e.status);
      try {
        setConnStatus(&info);
      } catch (std::exception& e) {
        vlog.error("%s", e.what());
      }
      sendStatus(client);
      sendClients(client);
      return;
    }

  case agent::MsgReverseConnect:
    {
      std::string host = msg.str();
      if (!msg.complete() || host.empty())
        break;
      vlog.info(_("Reverse connection to %s for the local user"),
                host.c_str());
      reverseConnects.emplace_back([this, host]() {
        try {
          std::string hostname;
          int port;
          getHostAndPort(host.c_str(), &hostname, &port, 5500);
          network::Socket* sock = new TcpSocket(hostname.c_str(), port);
          const std::lock_guard<std::mutex> a(reverseLock);
          reverseSockets.push_back(sock);
          SetEvent(reverseEvent);
        } catch (std::exception& e) {
          vlog.error(_("Reverse connection to %s failed: %s"), host.c_str(),
                     e.what());
        }
      });
      return;
    }

  default:
    vlog.error(_("Unknown message %u on the agent pipe"),
               (unsigned)msg.type());
    break;
  }

  agentServer.disconnect(client);
}

void VNCServerWin32::getConnInfo(ListConnInfo * listConn)
{
  std::list<network::Socket*> sockets;
  std::list<network::Socket*>::iterator i;

  listConn->Clear();
  listConn->setDisable(sockMgr.getDisable(&vncServer));

  vncServer.getSockets(&sockets);

  for (i = sockets.begin(); i != sockets.end(); i++) {
    rfb::SConnection* conn;
    int status;

    conn = vncServer.getConnection(*i);
    if (!conn)
      continue;

    if (!conn->authenticated())
      status = 3;
    else if (conn->accessCheck(rfb::AccessPtrEvents |
                               rfb::AccessKeyEvents |
                               rfb::AccessView))
      status = 0;
    else if (conn->accessCheck(rfb::AccessView))
      status = 1;
    else
      status = 2;

    listConn->addInfo((void*)(*i), (*i)->getPeerAddress(), status);
  }
}

void VNCServerWin32::setConnStatus(ListConnInfo* listConn)
{
  sockMgr.setDisable(&vncServer, listConn->getDisable());

  if (listConn->Empty())
    return;

  for (listConn->iBegin(); !listConn->iEnd(); listConn->iNext()) {
    network::Socket* sock;
    rfb::SConnection* conn;
    int status;

    sock = (network::Socket*)listConn->iGetConn();

    conn = vncServer.getConnection(sock);
    if (!conn)
      continue;

    status = listConn->iGetStatus();
    if (status == 3) {
      // VNCSConnectionST keeps the reason in a std::string: never null
      conn->close(_("Disconnected by the local user"));
    } else {
      rfb::AccessRights ar;

      ar = rfb::AccessDefault;

      switch (status) {
      case 0:
        ar |= rfb::AccessPtrEvents |
              rfb::AccessKeyEvents |
              rfb::AccessView;
        break;
      case 1:
        ar |= rfb::AccessView;
        ar &= ~(rfb::AccessPtrEvents |
                rfb::AccessKeyEvents);
        break;
      case 2:
        ar &= ~(rfb::AccessPtrEvents |
                rfb::AccessKeyEvents |
                rfb::AccessView);
        break;
      }
      conn->setAccessRights(ar);
    }
  }
}
