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

// -=- WinVNC Version 4.0 Main Routine

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "VNCServerWin32.h"
#include "AgentSecurity.h"
#include "resource.h"
#include "ListConnInfo.h"
#include "STrayIcon.h"
#include "Policy.h"
#include "SettingsKey.h"
#include "VNCServerService.h"

#include <core/Exception.h>
#include <core/LogWriter.h>
#include <core/i18n.h>
#include <core/string.h>

#include <network/TcpSocket.h>

#include <rfb_win32/ComputerName.h>
#include <rfb_win32/CurrentUser.h>
#include <rfb_win32/Service.h>

#include <rfb/SConnection.h>
#include <rfb/SecurityServer.h>
#ifdef HAVE_NETTLE
#include <rfb/SSecurityRSAAES.h>
#endif
#include <rfb_win32/Registry.h>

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

// The access mode (D21, D36). Each can also be set by policy, under
// HKLM\SOFTWARE\Policies\HeraldVNC\Server, which wins.
static StringParameter accessModeParam("AccessMode",
  _("Who decides whether a remote user gets control: Unattended, "
    "NotifyOnly, AllowUnlessRefused, RequireViewOnly or RequireReject"),
  "AllowUnlessRefused");
static IntParameter allowSecondsParam("AllowSeconds",
  _("Allow Unless Refused: seconds until a remote user gets control"),
  10, 3, 60);
static IntParameter promptSecondsParam("PromptSeconds",
  _("Require Authorization: seconds the local user has to answer"),
  30, 10, 120);
static IntParameter approvalMinutesParam("ApprovalMinutes",
  _("Require Authorization: how long an approval lasts by default, in "
    "minutes"), 60, 1, 1440);
static IntParameter cooldownSecondsParam("CooldownSeconds",
  _("Seconds after a refusal before the same remote user may try again"),
  10, 3, 600);
static BoolParameter requireUserNameParam("RequireNamedUsers",
  _("Only accept logins with a verified user name (a Windows account, or a name a trusted gateway vouches for)"), false);
static BoolParameter allowRaiseModeParam("AllowRaiseMode",
  _("Let the local user make the access mode stricter for their session"),
  true);
static BoolParameter remoteSecureDesktopParam("RemoteSecureDesktop",
  _("Let remote users use the secure desktop: UAC prompts, the lock and "
    "logon screens"), true);

static LogWriter accessLog("Access");
static BoolParameter bannerReserveSpace("BannerReserveSpace",
  _("Make the banner keep its space at the top like a taskbar, so windows "
    "are moved down for it; off, it floats above everything and moves "
    "nothing"), false);
static BoolParameter showBanner("ShowBanner",
  _("Show a banner across the top of every monitor while anyone is "
    "connected"), true);
static StringParameter bannerSize("BannerSize",
  _("How tall the banner is: Small, Medium or Large"), "Medium");
static IntParameter notificationSeconds("NotificationSeconds",
  _("How long the notification shows when someone connects, in seconds"),
  5, 3, 10);

// How often to look at who is connected, for the notifications
static const int SessionsCheckInterval = 250;

// How often to look for a change of signed-in user, and a dead agent
static const int AgentCheckInterval = 1000;
// The agent says something every second; this long silent and the
// notifications count as down, this long and it's ended and started
// again
static const uint64_t AgentSilenceLimit = 3000;
static const uint64_t AgentHungLimit = 10000;
// Waits before starting the agent again, after it ended this many times
// in a row soon after starting; an agent that ran a minute resets it
static const uint64_t AgentRestartDelays[] = {0, 1000, 2000, 5000, 10000,
                                              30000};
static const uint64_t AgentHealthyAfter = 60000;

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
      openServiceEvent("Global\\SessionEventHeraldVNC") : nullptr),
    vncServer(ComputerName().buf, &desktop),
    thread_id(-1), runServer(false), isDesktopStarted(false),
    config(&sockMgr), rfbSock(&sockMgr), trayIcon(nullptr),
    agentServer(&sockMgr, this),
    agentTimer(this, &VNCServerWin32::checkAgent),
    // The agent reads no settings; errors and connections go to its log
    agentProcess("heraldvnc-server.exe", "-noconsole -agent Log=*:file:30"),
    settingsTool("heraldvnc-config.exe",
                 isServiceProcess() ? "-noconsole -service" : "-noconsole -user"),
    agentLaunchedAt(0), watchedAgent(nullptr), agentHeardAt(0),
    agentFailures(0), indicatorDownReported(false),
    sessionsTimer(this, &VNCServerWin32::checkSessions),
    notifier(nullptr),
    reverseEvent(CreateEvent(nullptr, TRUE, FALSE, nullptr)),
    localState(access::Local::Active), promptUi(nullptr),
    answerEvent(CreateEvent(nullptr, TRUE, FALSE, nullptr))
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
  sockMgr.addEvent(answerEvent, this);
  if (sessionEvent)
    sockMgr.addEvent(sessionEvent, this);
}

VNCServerWin32::~VNCServerWin32() {
  delete trayIcon;
  delete notifier;

  // The agent quits by itself once the pipe is gone
  watchAgent(nullptr);
  agentServer.stop();
  agentProcess.detach();

  for (ReverseAttempt& r : reverseConnects)
    r.thread.join();
  for (network::Socket* s : reverseSockets)
    delete s;

  delete promptUi;

  // Stop the SDisplay from updating our state
  desktop.setStatusLocation(nullptr);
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
  std::string error;

  // -=- The access mode (for new connections) and the secure desktop
  //     come first, so nothing that fails below can leave them unset
  accessCfg = accessConfig();
  accessControl.setConfig(accessCfg);
  desktop.setRemoteSecureDesktop(remoteSecureDesktop());

  // -=- The TCP address filter, before any listener is opened with it.
  //     One that can't be used refuses every new connection.
  if (!rfbSock.setFilter(hosts, &error))
    configError(format(_("The Hosts setting can't be used, so no new "
                         "connections are accepted: %s"), error.c_str()));

  // -=- Make sure we're listening on the right ports.
  try {
    rfbSock.setServer(&vncServer);
    rfbSock.setPort(port_number, localHost);
  } catch (std::exception& e) {
    configError(format(_("Unable to listen on port %d: %s"),
                       (int)port_number, e.what()));
  }

  // -=- Update the tray icon tooltip text with IP addresses
  processAddressChange();

  // -=- The key's fingerprints, for people to compare with a viewer's
  publishKeyFingerprint();

  // -=- The notification settings may have changed too
  if (notifier)
    notifier->setSettings(notifierSettings());
  if (promptUi && !isServiceProcess())
    promptUi->setAnnounceSeconds(notifierSettings().toastSeconds);
  sendHello(-1);
}


int VNCServerWin32::run() {
  {
    const std::lock_guard<std::mutex> a(runLock);
    thread_id = GetCurrentThreadId();
    runServer = true;
  }

  // - Without the service, the notifications and prompts are ours to show
  if (!isServiceProcess()) {
    notifier = new Notifier(this);
    notifier->setSettings(notifierSettings());
    promptUi = new PromptWindow(this, false);
    promptUi->setAnnounceSeconds(notifierSettings().toastSeconds);
  }

  // - Create the tray icon (if possible). The service's tray is in
  //   the agent, which runs as the signed-in user.
  if (!isServiceProcess())
	  trayIcon = new STrayIconThread(*this, IDI_ICON, IDI_CONNECTED,
                                 IDI_ICON_DISABLE, IDI_CONNECTED_DISABLE,
                                 IDI_CONNECTED_BLINK, IDR_TRAY);

  // - Register for notification of configuration changes
  config.setCallback(this);
  if (isServiceProcess()) {
    // The service checked when it started; again in case someone has
    // loosened it since
    lockServiceSettings();
    config.setKey(HKEY_LOCAL_MACHINE, RegConfigPath);
  } else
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

bool VNCServerWin32::addClientShown() const {
  return STrayIconThread::showAddClient;
}

bool VNCServerWin32::getClientsInfo(ListConnInfo* LCInfo) {
  return queueCommand(GetClientsInfo, LCInfo, 0);
}

bool VNCServerWin32::setClientsStatus(ListConnInfo* LCInfo) {
  return queueCommand(SetClientsStatus, LCInfo, 0);
}

void VNCServerWin32::queryConnection(rfb::SConnection* conn)
{
  uint64_t id = conn->getId();
  // Safe to show, and marked if the security type didn't check it
  access::Identity who = {access::cleanName(conn->getUserName()),
                          conn->getSock()->getPeerAddress(),
                          !conn->isUserNameVerified(),
                          (conn->getAccessRights() &
                           (rfb::AccessPtrEvents | rfb::AccessKeyEvents)) == 0};

  // Control means whatever the security type allows
  fullRights[id] = conn->getAccessRights();
  connectedAt[id] = time(nullptr);
  // One the local user asked for (or an administrator, D46) goes in, but
  // through the same rules: audited, shown, and held while the
  // notifications are down
  if (conn->isReverseConnection())
    applyAccess(accessControl.connectedOut(id, who, GetTickCount64()));
  else
    applyAccess(accessControl.connected(id, who, GetTickCount64()));
  checkAccess();
}

void VNCServerWin32::connectionClosed(rfb::SConnection* conn)
{
  uint64_t id = conn->getId();
  accessControl.disconnected(id, GetTickCount64());
  fullRights.erase(id);
  connectedAt.erase(id);
}

void VNCServerWin32::configError(const std::string& message)
{
  vlog.error("%s", message.c_str());
  rfb::win32::reportEvent(VNCServerService::Name, EVENTLOG_ERROR_TYPE,
                          "Config", message.c_str());
}

void VNCServerWin32::publishKeyFingerprint()
{
#ifdef HAVE_NETTLE
  bool ra2 = false;
  for (core::EnumListEntry e : rfb::SecurityServer::secTypes) {
    if (strncasecmp(e.getValueStr().c_str(), "RA2", 3) == 0)
      ra2 = true;
  }
  if (!ra2)
    return;

  std::string shortForm, sha256;
  try {
    rfb::SSecurityRSAAES::keyFingerprints(&shortForm, &sha256);
  } catch (std::exception& e) {
    configError(format(_("The server's RSA-AES key can't be read: %s"),
                       e.what()));
    return;
  }
  if (sha256 == publishedKey)
    return;
  publishedKey = sha256;

  // Where the settings tool looks: beside the settings, not in them, so
  // that writing it doesn't count as a settings change
  try {
    rfb::win32::RegKey root(isServiceProcess() ? HKEY_LOCAL_MACHINE
                                               : HKEY_CURRENT_USER);
    rfb::win32::RegKey key;
    key.createKey(root, "Software\\HeraldVNC\\ServerKey");
    key.setString("Fingerprint", shortForm.c_str());
    key.setString("SHA256", sha256.c_str());
  } catch (std::exception& e) {
    vlog.error(_("Could not save the key's fingerprint for the settings "
                 "tool: %s"), e.what());
  }

  std::string text = format(_("The server's RSA-AES key, as viewers show "
                              "it: fingerprint %s, %s"),
                            shortForm.c_str(), sha256.c_str());
  vlog.info("%s", text.c_str());
  rfb::win32::reportEvent(VNCServerService::Name, EVENTLOG_INFORMATION_TYPE,
                          "Key", text.c_str());
#endif
}

access::Config VNCServerWin32::accessConfig()
{
  access::Config c;
  std::string mode = (const char*)accessModeParam;
  unsigned long v;

  // A typo or a policy of the wrong type gets the strictest mode, never
  // the default: the administrator meant something at least as strict
  if (readPolicyString("AccessMode", &mode) == PolicyRead::Invalid) {
    configError(_("The AccessMode policy isn't a string, so remote users "
                  "need approval (RequireReject)"));
    c.mode = access::Mode::RequireReject;
  } else if (!access::parseMode(mode, &c.mode)) {
    configError(format(_("Unknown AccessMode \"%s\", so remote users "
                         "need approval (RequireReject)"), mode.c_str()));
    c.mode = access::Mode::RequireReject;
  }
  c.allowSeconds = policyDword("AllowSeconds", &v) ? (int)v :
                   (int)allowSecondsParam;
  c.promptSeconds = policyDword("PromptSeconds", &v) ? (int)v :
                    (int)promptSecondsParam;
  c.approvalMinutes = policyDword("ApprovalMinutes", &v) ? (int)v :
                      (int)approvalMinutesParam;
  c.cooldownSeconds = policyDword("CooldownSeconds", &v) ? (int)v :
                      (int)cooldownSecondsParam;
  switch (readPolicyDword("RequireNamedUsers", &v)) {
  case PolicyRead::Found:
    c.requireUserName = v != 0;
    break;
  case PolicyRead::Invalid:
    configError(_("The RequireNamedUsers policy isn't a REG_DWORD, so "
                  "only logins with a user name are accepted"));
    c.requireUserName = true;
    break;
  default:
    c.requireUserName = requireUserNameParam;
    break;
  }
  return c;
}

bool VNCServerWin32::remoteSecureDesktop()
{
  unsigned long v;

  switch (readPolicyDword("RemoteSecureDesktop", &v)) {
  case PolicyRead::Found:
    return v != 0;
  case PolicyRead::Invalid:
    configError(_("The RemoteSecureDesktop policy isn't a REG_DWORD, so "
                  "remote users can't use the secure desktop"));
    return false;
  default:
    return remoteSecureDesktopParam;
  }
}

access::Local VNCServerWin32::detectLocal()
{
  DWORD session;
  WTSINFOEXW* info = nullptr;
  DWORD bytes;
  bool locked = false;

  if (isServiceProcess() && agentServer.user().empty())
    return access::Local::NobodySignedIn;

  if (ProcessIdToSessionId(GetCurrentProcessId(), &session) &&
      WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, session,
                                  WTSSessionInfoEx, (LPWSTR*)&info,
                                  &bytes) && info) {
    locked = (info->Level == 1) &&
             (info->Data.WTSInfoExLevel1.SessionFlags ==
              WTS_SESSIONSTATE_LOCK);
    WTSFreeMemory(info);
  }
  if (locked)
    return access::Local::Locked;

  if (!rfb::win32::inputDesktopIsDefault())
    return access::Local::SecureDesktop;
  return access::Local::Active;
}

rfb::AccessRights VNCServerWin32::fullRightsOf(rfb::SConnection* conn)
{
  auto f = fullRights.find(conn->getId());
  return f != fullRights.end() ? f->second : conn->getAccessRights();
}

rfb::AccessRights VNCServerWin32::viewOnlyRightsOf(rfb::SConnection* conn)
{
  // Watching only: no input, no clipboard either way, no resizing (R9)
  return fullRightsOf(conn) & (rfb::AccessView | rfb::AccessNonShared);
}

void VNCServerWin32::applyAccess(const std::vector<access::Action>& actions)
{
  for (const access::Action& a : actions) {
    rfb::SConnection* conn = vncServer.getConnectionById(a.id);
    if (!conn)
      continue;

    rfb::AccessRights full = fullRightsOf(conn);
    rfb::AccessRights viewOnly = viewOnlyRightsOf(conn);

    switch (a.kind) {
    case access::Action::Accept:
      conn->setAccessRights(full);
      vncServer.approveConnection(conn, true, nullptr);
      break;
    case access::Action::AcceptViewOnly:
      conn->setAccessRights(viewOnly);
      vncServer.approveConnection(conn, true, nullptr);
      break;
    case access::Action::Reject:
      vncServer.approveConnection(conn, false, a.reason.c_str());
      break;
    case access::Action::GrantControl:
      conn->setAccessRights(full);
      break;
    case access::Action::MakeViewOnly:
      conn->setAccessRights(viewOnly);
      break;
    case access::Action::Disconnect:
      conn->close(a.reason.c_str());
      break;
    }
  }

  // Every decision, wherever the Log setting sends things (HV-APP-13)
  for (const std::string& line : accessControl.takeAudit()) {
    accessLog.info("%s", line.c_str());
    rfb::win32::reportEvent(VNCServerService::Name,
                            EVENTLOG_INFORMATION_TYPE, "Access",
                            line.c_str());
  }
}

void VNCServerWin32::disconnectLocally(rfb::SConnection* conn,
                                       const char* reason)
{
  accessControl.localDisconnect(conn->getId(), GetTickCount64());
  // VNCSConnectionST keeps the reason in a std::string: never null
  conn->close(reason ? reason : "");
  checkAccess();
}

void VNCServerWin32::disconnectAllLocally(const char* reason)
{
  std::list<network::Socket*> sockets;

  vncServer.getSockets(&sockets);
  for (network::Socket* sock : sockets) {
    rfb::SConnection* conn = vncServer.getConnection(sock);
    // Ones already on their way out weren't the local user's doing
    if (conn && (conn->state() != rfb::SConnection::RFBSTATE_CLOSING))
      disconnectLocally(conn, reason);
  }
}

void VNCServerWin32::checkAccess()
{
  uint64_t now = GetTickCount64();
  access::Local local = detectLocal();

  if (local != localState) {
    localState = local;
    applyAccess(accessControl.setLocal(local, now));
    // The agent is needed on the user's desktop only
    updateIndicator(false);
  }
  applyAccess(accessControl.tick(now));

  // The tray's view: the mode and who waits for control
  agent::AccessState st = currentAccess();
  bool accessChanged;
  {
    const std::lock_guard<std::mutex> a(accessLock);
    accessChanged = (st.admin != accessShown.admin) ||
                    (st.session != accessShown.session) ||
                    (st.allowRaise != accessShown.allowRaise) ||
                    (st.waiting.size() != accessShown.waiting.size());
    for (size_t i = 0; !accessChanged && i < st.waiting.size(); i++)
      accessChanged = st.waiting[i].first != accessShown.waiting[i].first;
    accessShown = st;
  }
  if (accessChanged)
    sendAccess(-1);

  std::vector<access::Prompt> now_prompts = accessControl.prompts(now);
  bool changed = now_prompts.size() != prompts.size();
  for (size_t i = 0; !changed && i < prompts.size(); i++) {
    const access::Prompt& a = prompts[i];
    const access::Prompt& b = now_prompts[i];
    changed = (a.id != b.id) || (a.secondsLeft != b.secondsLeft) ||
              (a.paused != b.paused) || (a.connections != b.connections) ||
              (a.expiring != b.expiring);
  }
  if (!changed)
    return;
  prompts = now_prompts;

  // The agent (or our own window without the service) asks while the
  // user's desktop is there; on the lock and logon screens the SYSTEM
  // server asks itself
  bool userDesktop = (localState == access::Local::Active) ||
                     (localState == access::Local::SecureDesktop);
  std::vector<access::Prompt> none;
  if (isServiceProcess()) {
    sendPrompts(-1);
    bool onLockScreen = !userDesktop && !prompts.empty();
    if (onLockScreen && !promptUi)
      promptUi = new PromptWindow(this, true);
    else if (!onLockScreen && promptUi) {
      delete promptUi;
      promptUi = nullptr;
    }
    if (promptUi)
      promptUi->update(accessCfg.approvalMinutes, prompts);
  } else if (promptUi) {
    promptUi->update(accessCfg.approvalMinutes, userDesktop ? prompts : none);
  }
}

void VNCServerWin32::sendPrompts(int client)
{
  bool userDesktop = (localState == access::Local::Active) ||
                     (localState == access::Local::SecureDesktop);
  agent::MessageWriter msg(agent::MsgPrompts);
  agent::writePrompts(msg, accessCfg.approvalMinutes,
                      userDesktop ? prompts :
                      std::vector<access::Prompt>());
  agentServer.send(client, msg);
}

void VNCServerWin32::answerPrompt(uint64_t id, bool approve, int minutes)
{
  const std::lock_guard<std::mutex> a(answersLock);
  answers.push_back({Answer::Prompt, id, approve, minutes,
                     access::Mode::Unattended});
  SetEvent(answerEvent);
}

void VNCServerWin32::promptBusy(const std::vector<uint64_t>& ids)
{
  const std::lock_guard<std::mutex> a(answersLock);
  busyPrompts.insert(busyPrompts.end(), ids.begin(), ids.end());
  SetEvent(answerEvent);
}

void VNCServerWin32::raiseMode(access::Mode mode)
{
  const std::lock_guard<std::mutex> a(answersLock);
  answers.push_back({Answer::Raise, 0, false, 0, mode});
  SetEvent(answerEvent);
}

void VNCServerWin32::reverseConnect(const std::string& host)
{
  startReverseConnect(host);
}

void VNCServerWin32::launchTool(Tool tool)
{
  LaunchProcess& proc = settingsTool;
  (void)tool;  // the settings tool is the only one
  HANDLE token = INVALID_HANDLE_VALUE;
  DWORD session;

  try {
    // For the agent we are SYSTEM, and never hand a tool our own token;
    // without the service we already are the user (the tray's thread)
    if (isServiceProcess()) {
      if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
          !WTSQueryUserToken(session, &token))
        throw core::win32_error(_("Unable to find the signed-in user"),
                                GetLastError());
      proc.desktop = "WinSta0\\Default";
    }
    proc.waitForIdle = false;
    proc.start(token);
    // Not waited for: the stop tool ends us
    proc.detach();
  } catch (std::exception& e) {
    vlog.error(_("Unable to start a tool for the user: %s"), e.what());
  }
  if (token != INVALID_HANDLE_VALUE)
    CloseHandle(token);
}

void VNCServerWin32::startReverseConnect(const std::string& host)
{
  static const size_t MaxReverseAttempts = 4;

  // From the tray's thread too
  const std::lock_guard<std::mutex> a(reverseLock);

  for (auto it = reverseConnects.begin(); it != reverseConnects.end();) {
    if (*it->done) {
      it->thread.join();
      it = reverseConnects.erase(it);
    } else {
      ++it;
    }
  }
  if (reverseConnects.size() >= MaxReverseAttempts) {
    vlog.error(_("Not connecting to %s: %d connections to listening "
                 "viewers are still being made"), host.c_str(),
               (int)reverseConnects.size());
    return;
  }

  vlog.info(_("Reverse connection to %s for the local user"), host.c_str());
  auto done = std::make_shared<std::atomic<bool>>(false);
  reverseConnects.push_back({std::thread([this, host, done]() {
    try {
      std::string hostname;
      int port;
      getHostAndPort(host.c_str(), &hostname, &port, 5500);
      network::Socket* sock = new TcpSocket(hostname.c_str(), port);
      const std::lock_guard<std::mutex> b(reverseLock);
      reverseSockets.push_back(sock);
      SetEvent(reverseEvent);
    } catch (std::exception& e) {
      vlog.error(_("Reverse connection to %s failed: %s"), host.c_str(),
                 e.what());
    }
    *done = true;
  }), done});
}

void VNCServerWin32::giveControl(uint64_t id)
{
  const std::lock_guard<std::mutex> a(answersLock);
  answers.push_back({Answer::Give, id, false, 0, access::Mode::Unattended});
  SetEvent(answerEvent);
}

agent::AccessState VNCServerWin32::accessState() const
{
  const std::lock_guard<std::mutex> a(accessLock);
  return accessShown;
}

agent::AccessState VNCServerWin32::currentAccess()
{
  agent::AccessState st;
  unsigned long v;
  st.admin = accessCfg.mode;
  st.session = accessControl.effectiveMode();
  st.allowRaise = policyDword("AllowRaiseMode", &v) ? v != 0 :
                  (bool)allowRaiseModeParam;
  st.waiting = accessControl.waiting();
  return st;
}

void VNCServerWin32::sendAccess(int client)
{
  agent::MessageWriter msg(agent::MsgAccess);
  agent::writeAccess(msg, currentAccess());
  agentServer.send(client, msg);
}

void VNCServerWin32::doRaiseMode(access::Mode mode)
{
  if (!currentAccess().allowRaise) {
    vlog.error(_("The local user may not change the access mode"));
    return;
  }
  if (!accessControl.raiseMode(mode))
    return;
  applyAccess({});
  // Unattended has no toast; a stricter mode has
  if (notifier)
    notifier->setSettings(notifierSettings());
  sendHello(-1);
  checkAccess();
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
  if (watchedAgent && (event_ == watchedAgent)) {
    agentExited();
    return;
  }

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
      disconnectAllLocally((const char*)commandData);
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

    default:
      vlog.error(_("Unknown command %d queued"), command);
    };

    // Clear the command and signal completion
    {
      std::unique_lock<std::mutex> lock(commandLock);
      command = NoCommand;
      commandSig.notify_one();
    }
  } else if (event_ == answerEvent.h) {
    // The local user answered a prompt in this process
    std::vector<Answer> todo;
    std::vector<uint64_t> busy;
    {
      const std::lock_guard<std::mutex> a(answersLock);
      todo.swap(answers);
      busy.swap(busyPrompts);
    }
    // The countdown of these waits while the user chooses
    for (uint64_t id : busy)
      accessControl.holdPrompt(id, GetTickCount64());
    for (const Answer& a : todo) {
      if (a.kind == Answer::Prompt)
        applyAccess(accessControl.answer(a.id, a.approve, a.minutes,
                                         GetTickCount64()));
      else if (a.kind == Answer::Raise)
        doRaiseMode(a.mode);
      else
        applyAccess(accessControl.approveWaiting(a.id, 0, GetTickCount64()));
    }
    checkAccess();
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
    // Approvals, cool-downs and a raised mode were for the last user (R12)
    if (user != agentServer.user())
      accessControl.newSession();
    agentServer.start(user);
  } else {
    // Keeps trying for the command pipe (whoever has the name may let
    // go); AgentServer reports a failure once. The agent doesn't need it.
    agentServer.retry();
  }

  // Whether or not it shows a tray icon: the agent also shows the
  // toast, the banner and the prompts
  if (isServiceProcess() && !user.empty() && agentServer.isRunning())
    launchAgent();

  // Running but silent for long: end it, and it starts again
  if (watchedAgent && agentLaunchedAt &&
      (GetTickCount64() - (agentHeardAt ? agentHeardAt : agentLaunchedAt) >
       AgentHungLimit)) {
    vlog.error(_("The agent isn't answering: ending it"));
    TerminateProcess(watchedAgent, 1);
  }

  updateIndicator();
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
  int n = sizeof(AgentRestartDelays) / sizeof(AgentRestartDelays[0]);
  uint64_t delay = AgentRestartDelays[agentFailures < n ? agentFailures :
                                                          n - 1];
  if (agentLaunchedAt && (now - agentLaunchedAt) < delay)
    return;
  agentLaunchedAt = now;
  // Its handle goes when start() tidies up the last process
  watchAgent(nullptr);
  agentHeardAt = 0;

  if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
      !WTSQueryUserToken(session, &token)) {
    vlog.error(_("Unable to start the agent: no signed-in user (%lu)"),
               GetLastError());
    return;
  }

  // Its private channel: the agent gets one end and nothing else
  HANDLE channel = agentServer.openChannel();
  if (channel == INVALID_HANDLE_VALUE) {
    vlog.error(_("Unable to start the agent: no channel for it"));
    CloseHandle(token);
    return;
  }

  try {
    AgentSecurity security;
    char arg[32];

    // As the user, but out of reach of the user's other programs
    security.prepare(token);

    // On the user's own desktop, whatever is showing right now
    agentProcess.desktop = "WinSta0\\Default";
    agentProcess.waitForIdle = false;
    agentProcess.inheritHandles = {channel};
    snprintf(arg, sizeof(arg), "-channel %llx",
             (unsigned long long)(uintptr_t)channel);
    agentProcess.extraParams = arg;
    agentProcess.security = security.processSecurity();
    agentProcess.suspended = true;
    agentProcess.start(security.token());
    agentProcess.security = nullptr;
    agentProcess.suspended = false;

    // It mustn't run before its token is right
    try {
      security.finish(agentProcess.procInfo.hProcess);
    } catch (std::exception&) {
      TerminateProcess(agentProcess.procInfo.hProcess, 1);
      agentProcess.detach();
      throw;
    }
    ResumeThread(agentProcess.procInfo.hThread);
    watchAgent(agentProcess.procInfo.hProcess);
    vlog.info(_("Started the agent for the signed-in user"));
  } catch (std::exception& e) {
    agentProcess.security = nullptr;
    agentProcess.suspended = false;
    vlog.error(_("Unable to start the agent: %s"), e.what());
  }
  // The agent has its copy; ours would keep the channel open
  CloseHandle(channel);
  agentProcess.inheritHandles.clear();
  CloseHandle(token);
}

void VNCServerWin32::watchAgent(HANDLE process)
{
  if (watchedAgent)
    sockMgr.removeEvent(watchedAgent);
  watchedAgent = process;
  if (watchedAgent && !sockMgr.addEvent(watchedAgent, this)) {
    vlog.error("Unable to watch the agent");
    watchedAgent = nullptr;
  }
}

void VNCServerWin32::agentExited()
{
  DWORD code = 0;
  uint64_t now = GetTickCount64();

  GetExitCodeProcess(watchedAgent, &code);
  watchAgent(nullptr);
  agentHeardAt = 0;

  // Ended soon after starting: wait longer each time before the next
  if (agentLaunchedAt && (now - agentLaunchedAt < AgentHealthyAfter))
    agentFailures++;
  else
    agentFailures = 0;

  vlog.error(_("The agent ended (exit code %lu)"), code);
  updateIndicator();
  launchAgent();
}

bool VNCServerWin32::agentExpected()
{
  // Without the service there is no agent; on the lock and logon screens
  // the server asks itself
  if (!isServiceProcess() || agentServer.user().empty())
    return false;
  return (localState == access::Local::Active) ||
         (localState == access::Local::SecureDesktop);
}

void VNCServerWin32::updateIndicator(bool check)
{
  uint64_t now = GetTickCount64();
  bool alive = watchedAgent &&
               (WaitForSingleObject(watchedAgent, 0) == WAIT_TIMEOUT);
  bool heard = agentHeardAt && (now - agentHeardAt < AgentSilenceLimit);
  bool up = !agentExpected() || (alive && heard);
  // A new agent gets a moment to say hello before its absence counts as
  // a fault; remote users wait either way
  bool starting = !up && alive && !agentHeardAt && agentLaunchedAt &&
                  (now - agentLaunchedAt < AgentSilenceLimit);
  bool changed = up != accessControl.indicatorUp();

  if (!up && !starting && !indicatorDownReported) {
    std::string message =
      format(_("The notifications are down (%s): remote users are "
               "view-only, and new ones wait, until they are back"),
             alive ? _("the agent isn't answering") :
                     _("the agent isn't running"));
    vlog.error("%s", message.c_str());
    rfb::win32::reportEvent(VNCServerService::Name, EVENTLOG_WARNING_TYPE,
                            "Agent", message.c_str());
    indicatorDownReported = true;
  } else if (up && changed && indicatorDownReported) {
    std::string message = _("The notifications are back on the screen");
    vlog.info("%s", message.c_str());
    rfb::win32::reportEvent(VNCServerService::Name,
                            EVENTLOG_INFORMATION_TYPE, "Agent",
                            message.c_str());
    indicatorDownReported = false;
  } else if (changed) {
    vlog.info(up ? _("The agent is up") : _("Waiting for the agent"));
  }

  if (!changed)
    return;
  applyAccess(accessControl.setIndicator(up, now));
  if (check)
    checkAccess();
}

void VNCServerWin32::agentConnected(int client)
{
  sendHello(client);
  sendStatus(client);
  sendClients(client);
  sendSessions(client);
  sendPrompts(client);
  sendAccess(client);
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
  if (STrayIconThread::showAddClient)
    policy |= agent::PolicyShowAddClient;
  if (bannerReserveSpace)
    policy |= agent::PolicyBannerReserveSpace;

  agent::MessageWriter hello(agent::MsgHello);
  hello.u16(agent::ProtocolVersion);
  hello.u32(policy);
  hello.u8(notifierSettings().toastSeconds);
  hello.u8(showBanner);
  hello.u8((uint8_t)notifierSettings().bannerSize);
  agentServer.send(client, hello);
}

Notifier::Settings VNCServerWin32::notifierSettings()
{
  Notifier::Settings s;
  // Unattended PC: nobody to read it (R3); the banner and tray stay
  s.toastSeconds = accessControl.effectiveMode() == access::Mode::Unattended ?
                   0 : (int)notificationSeconds;
  s.banner = showBanner;
  s.bannerReserve = bannerReserveSpace;
  if (!Notifier::parseBannerSize((const char*)bannerSize, &s.bannerSize))
    vlog.error(_("Unknown BannerSize \"%s\", using Medium"),
               (const char*)bannerSize);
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
    access::Identity who = {access::cleanName(conn->getUserName()), "",
                            !conn->isUserNameVerified(), false};
    result.push_back({conn->getId(), access::label(who),
                      sock->getPeerAddress(),
                      conn->accessCheck(rfb::AccessPtrEvents |
                                        rfb::AccessKeyEvents)});
  }
  return result;
}

void VNCServerWin32::checkSessions(core::Timer* /*t*/)
{
  checkAccess();

  std::vector<Session> now = currentSessions();

  if (now != sessions) {
    bool announce = hasNewSession(sessions, now);
    sessions = now;
    sendSessions(-1);
    if (notifier)
      notifier->update(sessions);
    // Without the service the notice is ours too, in the prompt's window
    if (promptUi && !isServiceProcess()) {
      promptUi->setSessions(sessions);
      int seconds = notifierSettings().toastSeconds;
      if (announce && (seconds > 0))
        promptUi->announce(sessions, seconds);
    }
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
  info.addInfo(id, "", agent::ClientDisconnect);
  vlog.info(_("Disconnecting a client for the local user"));
  setClientsStatus(&info);
}

void VNCServerWin32::bannerCovered(const std::string& by, bool covered)
{
  // From the agent's channel, or our own notifier without the service
  std::string message;
  if (covered) {
    std::string who = access::cleanName(by);
    message = format(_("A window of %s is covering the banner that says "
                       "someone is connected"),
                     who.empty() ? _("an unknown program") : who.c_str());
    vlog.error("%s", message.c_str());
    rfb::win32::reportEvent(VNCServerService::Name, EVENTLOG_WARNING_TYPE,
                            "Agent", message.c_str());
  } else {
    message = _("The banner that says someone is connected can be seen "
                "again");
    vlog.info("%s", message.c_str());
    rfb::win32::reportEvent(VNCServerService::Name,
                            EVENTLOG_INFORMATION_TYPE, "Agent",
                            message.c_str());
  }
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
    for (info.iBegin(); !info.iEnd(); info.iNext())
      entries.push_back({info.iGetConn(), info.iGetAddress(),
                         (uint8_t)info.iGetStatus(), info.iGetName(),
                         info.iGetSince()});
  }

  agent::MessageWriter msg(agent::MsgClients);
  agent::writeClients(msg, !info.getDisable(), entries, true);
  agentServer.send(client, msg);
}

void VNCServerWin32::agentMessage(int client, const Sender& from,
                                  agent::MessageReader& msg)
{
  // With the service, commands on the named pipe may ask for the
  // state, disconnect everyone and (as an administrator) connect out.
  // Everything that grants or changes access comes from the agent's
  // private channel only. A server running as the user is itself one
  // of the user's processes, so there's nothing to keep from them.
  // Anything from the agent says it's alive (it refreshes every second)
  if (from.agent) {
    agentHeardAt = GetTickCount64();
    updateIndicator();
  }

  switch (msg.type()) {
  case agent::MsgRefresh:
  case agent::MsgDisconnectAll:
  case agent::MsgReverseConnect:
    break;
  default:
    if (isServiceProcess() && !from.agent) {
      vlog.error(_("Refused message %u from a command: only the agent "
                   "may send it"), (unsigned)msg.type());
      agentServer.disconnect(client);
      return;
    }
    break;
  }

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
    disconnectAllLocally(_("Disconnected by the local user"));
    return;

  case agent::MsgSetClients:
    {
      bool acceptNew;
      std::vector<agent::ClientEntry> entries;
      ListConnInfo info;

      if (!agent::readClients(msg, &acceptNew, &entries, false))
        break;
      // Ids we never handed out match no connection
      info.setDisable(!acceptNew);
      for (const agent::ClientEntry& e : entries)
        info.addInfo(e.id, "", e.status);
      try {
        setConnStatus(&info);
      } catch (std::exception& e) {
        vlog.error("%s", e.what());
      }
      sendStatus(client);
      sendClients(client);
      return;
    }

  case agent::MsgAnswer:
    {
      uint64_t id = msg.u64();
      bool approve = msg.u8() != 0;
      int minutes = msg.u16();
      if (!msg.complete())
        break;
      applyAccess(accessControl.answer(id, approve, minutes,
                                       GetTickCount64()));
      checkAccess();
      return;
    }

  case agent::MsgRaiseMode:
    {
      uint8_t mode = msg.u8();
      if (!msg.complete() || (mode > (uint8_t)access::Mode::RequireReject))
        break;
      doRaiseMode((access::Mode)mode);
      return;
    }

  case agent::MsgBannerCovered:
    {
      bool covered = msg.u8() != 0;
      std::string by = msg.str();
      if (!msg.complete())
        break;
      bannerCovered(by, covered);
      return;
    }

  case agent::MsgLaunch:
    {
      uint8_t tool = msg.u8();
      if (!msg.complete() || (tool > (uint8_t)Tool::Settings))
        break;
      launchTool((Tool)tool);
      return;
    }

  case agent::MsgPromptBusy:
    {
      std::vector<uint64_t> ids;
      if (!agent::readBusy(msg, &ids))
        break;
      vlog.debug("The local user is choosing in %u prompt(s)",
                 (unsigned)ids.size());
      for (uint64_t id : ids)
        accessControl.holdPrompt(id, GetTickCount64());
      checkAccess();
      return;
    }

  case agent::MsgGiveControl:
    {
      uint64_t id = msg.u64();
      if (!msg.complete())
        break;
      applyAccess(accessControl.approveWaiting(id, 0, GetTickCount64()));
      checkAccess();
      return;
    }

  case agent::MsgReverseConnect:
    {
      std::string host = msg.str();
      if (!msg.complete() || host.empty())
        break;
      // From a command: only an administrator may make the server
      // connect out, unless the server is the user's own
      if (!from.agent && !from.admin && isServiceProcess()) {
        vlog.error(_("Refused a reverse connection to %s: only an "
                     "administrator, or the tray, can ask for one"),
                   host.c_str());
        return;
      }
      startReverseConnect(host);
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

    std::string name;
    uint64_t since = 0;
    if (conn->authenticated()) {
      // Safe to show, and marked if the security type didn't check it
      access::Identity who = {access::cleanName(conn->getUserName()), "",
                              !conn->isUserNameVerified(), false};
      name = access::label(who);
    }
    auto at = connectedAt.find(conn->getId());
    if (at != connectedAt.end())
      since = at->second;

    listConn->addInfo(conn->getId(), (*i)->getPeerAddress(), status,
                      name.c_str(), since);
  }
}

void VNCServerWin32::setConnStatus(ListConnInfo* listConn)
{
  uint64_t now = GetTickCount64();

  sockMgr.setDisable(&vncServer, listConn->getDisable());

  if (listConn->Empty())
    return;

  // Through the access rules, and never more than the connection
  // authenticated with (fullRights)
  for (listConn->iBegin(); !listConn->iEnd(); listConn->iNext()) {
    rfb::SConnection* conn;
    int status;

    conn = vncServer.getConnectionById(listConn->iGetConn());
    if (!conn)
      continue;
    uint64_t id = conn->getId();

    status = listConn->iGetStatus();
    if (status == agent::ClientDisconnect) {
      disconnectLocally(conn, _("Disconnected by the local user"));
      continue;
    }
    // Still in the handshake: nothing to change yet
    if (!conn->authenticated())
      continue;

    switch (status) {
    case agent::ClientFullControl:
      applyAccess(accessControl.localGrant(id, now));
      // Back from "stopped", if it already had control
      if (accessControl.hasControl(id))
        conn->setAccessRights(fullRightsOf(conn));
      break;
    case agent::ClientViewOnly:
    case agent::ClientStopped:
      applyAccess(accessControl.localViewOnly(id, now));
      if (accessControl.hasControl(id))
        break;
      // Stopped: not even the picture
      conn->setAccessRights(status == agent::ClientStopped ?
                            (viewOnlyRightsOf(conn) & ~rfb::AccessView) :
                            viewOnlyRightsOf(conn));
      break;
    }
  }
  checkAccess();
}
