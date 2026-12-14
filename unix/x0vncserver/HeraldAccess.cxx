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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <list>

#include <core/Configuration.h>
#include <core/LogWriter.h>
#include <core/i18n.h>
#include <core/string.h>

#include <network/Socket.h>

#include <rfb/SConnection.h>

#include "HeraldAccess.h"

using namespace herald;

static core::LogWriter vlog("HeraldAccess");
static core::LogWriter accessLog("Access");

// The same names and meanings as the Windows server (D21, D36)
static core::StringParameter agentParam("Agent",
  "The agent that asks the local user and shows the notifications: a "
  "path, empty for heraldvnc-agent next to this program, or \"none\" "
  "to use the old connection dialog",
  "");
static core::StringParameter accessModeParam("AccessMode",
  "Who decides whether a remote user gets control: Unattended, "
  "NotifyOnly, AllowUnlessRefused, RequireViewOnly or RequireReject",
  "AllowUnlessRefused");
static core::IntParameter allowSecondsParam("AllowSeconds",
  "Allow Unless Refused: seconds until a remote user gets control",
  10, 3, 60);
static core::IntParameter promptSecondsParam("PromptSeconds",
  "Require Authorization: seconds the local user has to answer",
  30, 10, 120);
static core::IntParameter approvalMinutesParam("ApprovalMinutes",
  "Require Authorization: how long an approval lasts by default, in "
  "minutes", 60, 1, 1440);
static core::IntParameter cooldownSecondsParam("CooldownSeconds",
  "Seconds after a refusal before the same remote user may try again",
  10, 3, 600);
static core::BoolParameter requireUserNameParam("RequireNamedUsers",
  "Only accept logins with a verified user name (an account, or a name a trusted gateway vouches for)", false);

// What the agent shows (the same names as the Windows server)
static core::BoolParameter showBanner("ShowBanner",
  "Show a banner across the top of every monitor while anyone is "
  "connected", true);
static core::BoolParameter bannerReserveSpace("BannerReserveSpace",
  "Make the banner a dock window that keeps its space at the top, so "
  "windows are moved down for it and a fullscreen window can cover it; "
  "off, it stays above everything and moves nothing", false);
static core::StringParameter bannerSize("BannerSize",
  "How tall the banner is: Small, Medium or Large", "Medium");
static core::IntParameter notificationSeconds("NotificationSeconds",
  "How long the notification shows when someone connects, in seconds",
  5, 3, 10);
static core::BoolParameter allowRaiseMode("AllowRaiseMode",
  "Let the local user make the access mode stricter for their session",
  true);

// The agent says something every second; this long silent and the
// notifications count as down, this long and it's ended and started again
static const uint64_t AgentSilenceLimit = 3000;
static const uint64_t AgentHungLimit = 10000;
// Waits before starting the agent again, after it ended this many times in
// a row soon after starting; an agent that ran a minute resets it
static const uint64_t AgentRestartDelays[] = {0, 1000, 2000, 5000, 10000,
                                              30000};
static const uint64_t AgentHealthyAfter = 60000;
// More than this waiting to be sent: the agent isn't reading
static const size_t MaxQueued = 256 * 1024;

HeraldAccess::HeraldAccess(rfb::VNCServer* server_)
  : server(server_), localState(access::Local::Active), child(-1),
    channel(-1), launchedAt(0), heardAt(0), failures(0),
    indicatorDownReported(false), helloSent(false), lockReported(false)
{
  accessCfg = config();
  controller.setConfig(accessCfg);
  // Nobody sees anything until the agent is up
  controller.setIndicator(false, now());
  launchAgent();
}

HeraldAccess::~HeraldAccess()
{
  closeChannel();
  if (child > 0) {
    kill(child, SIGTERM);
    waitpid(child, nullptr, 0);
  }
}

bool HeraldAccess::enabled()
{
  return strcasecmp(agentParam, "none") != 0;
}

uint64_t HeraldAccess::now()
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

access::Config HeraldAccess::config()
{
  access::Config c;
  std::string mode = (const char*)accessModeParam;

  // A typo gets the strictest mode, never the default: whoever wrote it
  // meant something at least as strict
  if (!access::parseMode(mode, &c.mode)) {
    vlog.error(_("Unknown AccessMode \"%s\", so remote users need "
                 "approval (RequireReject)"), mode.c_str());
    c.mode = access::Mode::RequireReject;
  }
  c.allowSeconds = allowSecondsParam;
  c.promptSeconds = promptSecondsParam;
  c.approvalMinutes = approvalMinutesParam;
  c.cooldownSeconds = cooldownSecondsParam;
  c.requireUserName = requireUserNameParam;
  // The lock screen can't show our prompt (there is no server-side asking
  // there as on Windows): a locked screen means nobody is using the
  // computer, so Allow Unless Refused lets people in at once and Require
  // asks on unlock (D86)
  c.promptOnLockScreen = false;
  return c;
}

// -=- The connections

void HeraldAccess::queryConnection(rfb::SConnection* conn)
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
  connectedAt[id] = (uint64_t)time(nullptr);
  // One the local user asked for goes in too, through the same rules:
  // audited, shown, and held while the notifications are down
  if (conn->isReverseConnection())
    applyAccess(controller.connectedOut(id, who, now()));
  else
    applyAccess(controller.connected(id, who, now()));
  service();
}

void HeraldAccess::connectionClosed(rfb::SConnection* conn)
{
  controller.disconnected(conn->getId(), now());
  fullRights.erase(conn->getId());
  connectedAt.erase(conn->getId());
  service();
}

rfb::AccessRights HeraldAccess::fullRightsOf(rfb::SConnection* conn)
{
  auto f = fullRights.find(conn->getId());
  return f != fullRights.end() ? f->second : conn->getAccessRights();
}

rfb::AccessRights HeraldAccess::viewOnlyRightsOf(rfb::SConnection* conn)
{
  // Watching only: no input, no clipboard either way, no resizing (R9)
  return fullRightsOf(conn) & (rfb::AccessView | rfb::AccessNonShared);
}

void HeraldAccess::applyAccess(const std::vector<access::Action>& actions)
{
  for (const access::Action& a : actions) {
    rfb::SConnection* conn = server->getConnectionById(a.id);
    if (!conn)
      continue;

    rfb::AccessRights full = fullRightsOf(conn);
    rfb::AccessRights viewOnly = viewOnlyRightsOf(conn);

    switch (a.kind) {
    case access::Action::Accept:
      conn->setAccessRights(full);
      server->approveConnection(conn, true, nullptr);
      break;
    case access::Action::AcceptViewOnly:
      conn->setAccessRights(viewOnly);
      server->approveConnection(conn, true, nullptr);
      break;
    case access::Action::Reject:
      server->approveConnection(conn, false, a.reason.c_str());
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
  for (const std::string& line : controller.takeAudit())
    accessLog.info("%s", line.c_str());
}

// -=- The agent

std::string HeraldAccess::agentPath()
{
  std::string path = (const char*)agentParam;
  if (!path.empty())
    return path;

  // Next to this program
  char self[PATH_MAX];
  ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
  if (n <= 0)
    return "heraldvnc-agent";
  self[n] = '\0';
  std::string dir = self;
  size_t slash = dir.rfind('/');
  return (slash == std::string::npos ? std::string() :
                                       dir.substr(0, slash + 1)) +
         "heraldvnc-agent";
}

void HeraldAccess::launchAgent()
{
  if (child > 0)
    return;

  uint64_t t = now();
  int n = sizeof(AgentRestartDelays) / sizeof(AgentRestartDelays[0]);
  uint64_t delay = AgentRestartDelays[failures < n ? failures : n - 1];
  if (launchedAt && (t - launchedAt) < delay)
    return;
  launchedAt = t;
  heardAt = 0;
  lockReported = false;

  std::string path = agentPath();
  int sv[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) < 0) {
    vlog.error(_("Unable to start the agent: %s"), strerror(errno));
    return;
  }

  // The child's end, as a number the agent can be told; the server's end
  // stays ours
  char arg[32];
  snprintf(arg, sizeof(arg), "%d", sv[1]);

  // Every descriptor but the channel is closed in the child: the X
  // connection, the listeners and the clients' sockets stay ours
  long maxFd = sysconf(_SC_OPEN_MAX);
  if (maxFd < 0 || maxFd > 65536)
    maxFd = 65536;
  pid_t parent = getpid();

  pid_t pid = fork();
  if (pid < 0) {
    vlog.error(_("Unable to start the agent: %s"), strerror(errno));
    close(sv[0]);
    close(sv[1]);
    return;
  }
  if (pid == 0) {
    // The agent is not ours to outlive us
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    // Gone already? (not getppid() == 1: a subreaper may adopt us)
    if (getppid() != parent)
      _exit(1);
    // Its end loses the close-on-exec flag; nothing else crosses
    int fl = fcntl(sv[1], F_GETFD);
    if (fl >= 0)
      fcntl(sv[1], F_SETFD, fl & ~FD_CLOEXEC);
    for (int fd = 3; fd < maxFd; fd++) {
      if (fd != sv[1])
        close(fd);
    }
    signal(SIGINT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    signal(SIGHUP, SIG_DFL);
    signal(SIGPIPE, SIG_DFL);
    execl(path.c_str(), path.c_str(), "--channel", arg, (char*)nullptr);
    // Written without stdio: this is a forked copy
    static const char msg[] = "heraldvnc: unable to run the agent\n";
    ssize_t r = write(2, msg, sizeof(msg) - 1);
    (void)r;
    _exit(127);
  }

  close(sv[1]);
  fcntl(sv[0], F_SETFL, fcntl(sv[0], F_GETFL) | O_NONBLOCK);
  channel = sv[0];
  child = pid;
  incoming = agent::MessageBuffer();
  outgoing.clear();
  helloSent = false;
  vlog.info(_("Started the agent (%s)"), path.c_str());
  sendHello();
}

void HeraldAccess::closeChannel()
{
  if (channel >= 0)
    close(channel);
  channel = -1;
  outgoing.clear();
  incoming = agent::MessageBuffer();
}

void HeraldAccess::agentGone(const char* why, bool reaped)
{
  vlog.error(_("The agent is gone (%s)"), why);
  closeChannel();
  if (child > 0) {
    // Ended soon after starting: wait longer each time before the next
    uint64_t t = now();
    if (launchedAt && (t - launchedAt < AgentHealthyAfter))
      failures++;
    else
      failures = 0;
    if (!reaped) {
      kill(child, SIGKILL);
      waitpid(child, nullptr, 0);
    }
    child = -1;
  }
  heardAt = 0;
  lockReported = false;
  // Its prompts go with it. The last lock state stays: the screen may
  // well still be locked, and the new agent says so when it starts
  prompts.clear();
  updateIndicator();
}

void HeraldAccess::updateIndicator()
{
  uint64_t t = now();
  bool alive = child > 0 && channel >= 0;
  bool heard = heardAt && (t - heardAt < AgentSilenceLimit);
  // Up once it has also said whether the screen is locked: before that a
  // prompt could be started for a screen nobody can see
  bool up = alive && heard && lockReported;
  // A new agent gets a moment to say hello before its absence counts as
  // a fault; remote users wait either way
  bool starting = !up && alive && !(heardAt && lockReported) && launchedAt &&
                  (t - launchedAt < AgentSilenceLimit);
  bool changed = up != controller.indicatorUp();

  if (!up && !starting && !indicatorDownReported) {
    vlog.error(_("The notifications are down (%s): remote users are "
                 "view-only, and new ones wait, until they are back"),
               alive ? _("the agent isn't answering") :
                       _("the agent isn't running"));
    indicatorDownReported = true;
  } else if (up && changed && indicatorDownReported) {
    vlog.info(_("The notifications are back on the screen"));
    indicatorDownReported = false;
  } else if (changed) {
    vlog.info(up ? _("The agent is up") : _("Waiting for the agent"));
  }

  if (changed)
    applyAccess(controller.setIndicator(up, t));
}

void HeraldAccess::queue(agent::MessageWriter& msg)
{
  if (channel < 0)
    return;
  const std::vector<uint8_t>& d = msg.data();
  outgoing.insert(outgoing.end(), d.begin(), d.end());
  if (outgoing.size() > MaxQueued) {
    agentGone(_("it isn't reading"));
    return;
  }
  flush();
}

bool HeraldAccess::flush()
{
  while (channel >= 0 && !outgoing.empty()) {
    ssize_t n = send(channel, outgoing.data(), outgoing.size(),
                     MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK)
        return true;
      agentGone(strerror(errno));
      return false;
    }
    outgoing.erase(outgoing.begin(), outgoing.begin() + n);
  }
  return true;
}

void HeraldAccess::handleWrite()
{
  flush();
}

void HeraldAccess::sendHello()
{
  if (helloSent)
    return;
  helloSent = true;

  uint32_t policy = 0;
  if (bannerReserveSpace)
    policy |= agent::PolicyBannerReserveSpace;
  // The banner: Small, Medium or Large
  uint8_t size = 1;
  std::string name = (const char*)bannerSize;
  const char* sizes[] = {"small", "medium", "large"};
  bool known = false;
  for (int i = 0; i < 3; i++) {
    if (strcasecmp(name.c_str(), sizes[i]) == 0) {
      size = i;
      known = true;
    }
  }
  if (!known)
    vlog.error(_("Unknown BannerSize \"%s\", using Medium"), name.c_str());

  agent::MessageWriter hello(agent::MsgHello);
  hello.u16(agent::ProtocolVersion);
  hello.u32(policy);
  // Unattended PC: nobody to read a toast; the banner and tray stay
  hello.u8(controller.effectiveMode() == access::Mode::Unattended ?
           0 : (int)notificationSeconds);
  hello.u8(showBanner ? 1 : 0);
  hello.u8(size);
  queue(hello);
  // What it needs to start from
  agent::MessageWriter p(agent::MsgPrompts);
  agent::writePrompts(p, accessCfg.approvalMinutes, prompts);
  queue(p);
  sessions.clear();
  sendSessions();
  sendStatus();
  sendClients();
  sendAccess();
}

std::vector<Session> HeraldAccess::currentSessions()
{
  std::list<network::Socket*> sockets;
  std::vector<Session> result;

  server->getSockets(&sockets);
  for (network::Socket* sock : sockets) {
    rfb::SConnection* conn = server->getConnection(sock);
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

void HeraldAccess::sendSessions()
{
  agent::MessageWriter msg(agent::MsgSessions);
  agent::writeSessions(msg, sessions);
  queue(msg);
}

void HeraldAccess::sendStatus()
{
  std::string tip = sessions.empty() ?
    std::string(_("HeraldVNC: nobody is connected")) :
    plainText(notificationText(sessions, 5));
  agent::MessageWriter msg(agent::MsgStatus);
  msg.u8(!sessions.empty());
  msg.u8(1);
  msg.str(tip);
  queue(msg);
}

void HeraldAccess::sendClients()
{
  std::vector<agent::ClientEntry> entries;
  for (const Session& s : sessions) {
    uint64_t since = 0;
    auto f = connectedAt.find(s.id);
    if (f != connectedAt.end())
      since = f->second;
    entries.push_back({s.id, s.address,
                       (uint8_t)(s.control ? agent::ClientFullControl :
                                             agent::ClientViewOnly),
                       s.name, since});
  }
  agent::MessageWriter msg(agent::MsgClients);
  agent::writeClients(msg, true, entries, true);
  queue(msg);
}

void HeraldAccess::disconnectLocally(rfb::SConnection* conn,
                                     const char* reason)
{
  controller.localDisconnect(conn->getId(), now());
  // VNCSConnectionST keeps the reason in a std::string: never null
  conn->close(reason ? reason : "");
}

// The agent's view of who is connected, when it changed
void HeraldAccess::refreshNotifications()
{
  std::vector<Session> now_ = currentSessions();
  if (now_ == sessions)
    return;
  bool wasUnattended = false;
  (void)wasUnattended;
  sessions = now_;
  sendSessions();
  sendStatus();
  sendClients();
}

void HeraldAccess::sendPrompts()
{
  agent::MessageWriter msg(agent::MsgPrompts);
  agent::writePrompts(msg, accessCfg.approvalMinutes, prompts);
  queue(msg);
}

void HeraldAccess::sendAccess()
{
  agent::MessageWriter msg(agent::MsgAccess);
  agent::writeAccess(msg, accessShown);
  queue(msg);
}

void HeraldAccess::handleRead()
{
  uint8_t buf[4096];

  while (channel >= 0) {
    ssize_t n = recv(channel, buf, sizeof(buf), 0);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK)
        break;
      agentGone(strerror(errno));
      return;
    }
    if (n == 0) {
      agentGone(_("it quit"));
      return;
    }

    incoming.feed(buf, n);
    agent::MessageReader msg;
    while (incoming.next(&msg)) {
      // Anything from the agent says it's alive (it refreshes every
      // second)
      heardAt = now();
      handle(msg);
      if (channel < 0)
        return;
    }
    if (incoming.bad()) {
      agentGone(_("malformed message"));
      return;
    }
  }
  updateIndicator();
  service();
}

void HeraldAccess::handle(agent::MessageReader& msg)
{
  switch (msg.type()) {
  case agent::MsgRefresh:
    if (msg.complete())
      return;
    break;

  case agent::MsgLocal:
    {
      access::Local local;
      if (!agent::readLocal(msg, &local))
        break;
      if (local != localState) {
        localState = local;
        applyAccess(controller.setLocal(local, now()));
      }
      // The lock state is known: the notifications can count as up
      lockReported = true;
      updateIndicator();
      return;
    }

  case agent::MsgAnswer:
    {
      uint64_t id = msg.u64();
      bool approve = msg.u8() != 0;
      int minutes = msg.u16();
      if (!msg.complete())
        break;
      applyAccess(controller.answer(id, approve, minutes, now()));
      return;
    }

  case agent::MsgDisconnectAll:
    {
      if (!msg.complete())
        break;
      vlog.info(_("Disconnecting all clients for the local user"));
      for (const Session& s : currentSessions()) {
        rfb::SConnection* conn = server->getConnectionById(s.id);
        if (conn)
          disconnectLocally(conn, _("Disconnected by the local user"));
      }
      service();
      return;
    }

  case agent::MsgSetClients:
    {
      bool acceptNew;
      std::vector<agent::ClientEntry> entries;
      if (!agent::readClients(msg, &acceptNew, &entries, false))
        break;
      for (const agent::ClientEntry& e : entries) {
        rfb::SConnection* conn = server->getConnectionById(e.id);
        if (!conn)
          continue;
        switch (e.status) {
        case agent::ClientDisconnect:
          vlog.info(_("Disconnecting a client for the local user"));
          disconnectLocally(conn, _("Disconnected by the local user"));
          break;
        case agent::ClientViewOnly:
          applyAccess(controller.localViewOnly(e.id, now()));
          break;
        case agent::ClientFullControl:
          applyAccess(controller.localGrant(e.id, now()));
          break;
        default:
          break;
        }
      }
      service();
      return;
    }

  case agent::MsgPromptBusy:
    {
      std::vector<uint64_t> ids;
      if (!agent::readBusy(msg, &ids))
        break;
      // The user is choosing in these: their countdown waits
      for (uint64_t id : ids)
        controller.holdPrompt(id, now());
      service();
      return;
    }

  case agent::MsgGiveControl:
    {
      uint64_t id = msg.u64();
      if (!msg.complete())
        break;
      applyAccess(controller.approveWaiting(id, 0, now()));
      service();
      return;
    }

  case agent::MsgRaiseMode:
    {
      uint8_t mode = msg.u8();
      if (!msg.complete() || (mode > (uint8_t)access::Mode::RequireReject))
        break;
      if (!allowRaiseMode) {
        vlog.error(_("The local user may not change the access mode"));
        return;
      }
      if (controller.raiseMode((access::Mode)mode)) {
        applyAccess({});
        // Unattended has no toast; a stricter mode has
        helloSent = false;
        sendHello();
        service();
      }
      return;
    }

  case agent::MsgBannerCovered:
    {
      bool covered = msg.u8() != 0;
      std::string by = msg.str();
      if (!msg.complete())
        break;
      if (covered)
        vlog.error(_("A window of %s is covering the banner that says "
                     "someone is connected"),
                   by.empty() ? _("an unknown program") : by.c_str());
      else
        vlog.info(_("The banner that says someone is connected can be seen "
                    "again"));
      return;
    }

  default:
    vlog.error(_("Unknown message %u from the agent"),
               (unsigned)msg.type());
    break;
  }
  agentGone(_("it sent something wrong"));
}

int HeraldAccess::service()
{
  uint64_t t = now();

  // Ended?
  if (child > 0) {
    int status;
    if (waitpid(child, &status, WNOHANG) == child) {
      agentGone(WIFEXITED(status) ?
                  core::format(_("exit %d"), WEXITSTATUS(status)).c_str() :
                  _("killed"), true);
    } else if (launchedAt &&
               (t - (heardAt ? heardAt : launchedAt) > AgentHungLimit)) {
      // Running but silent for long: end it, and it starts again
      vlog.error(_("The agent isn't answering: ending it"));
      agentGone(_("silent"));
    }
  }
  if (child <= 0)
    launchAgent();

  updateIndicator();
  applyAccess(controller.tick(t));
  refreshNotifications();

  // The agent's view: who is asked, and the mode
  std::vector<access::Prompt> nowPrompts = controller.prompts(t);
  bool changed = nowPrompts.size() != prompts.size();
  for (size_t i = 0; !changed && i < prompts.size(); i++) {
    const access::Prompt& a = prompts[i];
    const access::Prompt& b = nowPrompts[i];
    changed = (a.id != b.id) || (a.secondsLeft != b.secondsLeft) ||
              (a.paused != b.paused) || (a.connections != b.connections) ||
              (a.expiring != b.expiring);
  }
  if (changed) {
    prompts = nowPrompts;
    sendPrompts();
  }

  agent::AccessState st;
  st.admin = accessCfg.mode;
  st.session = controller.effectiveMode();
  st.allowRaise = allowRaiseMode;
  st.waiting = controller.waiting();
  bool accessChanged = (st.admin != accessShown.admin) ||
                       (st.session != accessShown.session) ||
                       (st.waiting.size() != accessShown.waiting.size());
  for (size_t i = 0; !accessChanged && i < st.waiting.size(); i++)
    accessChanged = st.waiting[i].first != accessShown.waiting[i].first;
  if (accessChanged) {
    accessShown = st;
    sendAccess();
  }

  // Check again within a second: the agent's heartbeat and the prompts'
  // countdowns need it; sooner if the controller has a deadline
  int wait = 1000;
  uint64_t due = controller.nextDeadline();
  if (due) {
    int ms = due > t ? (int)std::min<uint64_t>(due - t, 1000) : 0;
    wait = std::min(wait, ms);
  }
  return wait;
}
