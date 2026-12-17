/* Copyright 2026 Mike Brady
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

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QApplication>
#include <QMenu>
#include <QSocketNotifier>
#include <QTimer>
#include <QtDBus/QtDBus>

#include "Agent.h"
#include "Banner.h"
#include "PromptWindow.h"
#include "Tray.h"

using namespace herald;

// The screen saver's lock; KDE 4 and Plasma 5 both answer it
static const char* ScreenSaverService = "org.freedesktop.ScreenSaver";
static const char* ScreenSaverPath = "/ScreenSaver";
static const char* ScreenSaverInterface = "org.freedesktop.ScreenSaver";

// The server counts us as gone after 3 s of silence
static const int HeartbeatMs = 1000;
// The signal is the quick way; this catches a missed one
static const int LockPollMs = 3000;
static const size_t MaxQueued = 256 * 1024;

Agent::Agent(int fd_)
  : fd(fd_), readNotifier(nullptr), writeNotifier(nullptr), beat(nullptr),
    lockPoll(nullptr), prompt(nullptr), banners(nullptr),
    tray(nullptr), toastSeconds(5), announcePending(false), announceOnUnlock(false), locked(false),
    lockKnown(false)
{
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  fcntl(fd, F_SETFD, FD_CLOEXEC);

  readNotifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
  connect(readNotifier, SIGNAL(activated(int)), this, SLOT(readable()));
  writeNotifier = new QSocketNotifier(fd, QSocketNotifier::Write, this);
  writeNotifier->setEnabled(false);
  connect(writeNotifier, SIGNAL(activated(int)), this, SLOT(writable()));

  prompt = new PromptWindow();
  connect(prompt, SIGNAL(answered(quint64, bool, int)),
          this, SLOT(answered(quint64, bool, int)));

  connect(prompt, SIGNAL(disconnectSession(quint64)),
          this, SLOT(disconnectSession(quint64)));
  connect(prompt, SIGNAL(disconnectAll()), this, SLOT(disconnectAll()));
  connect(prompt, SIGNAL(busy()), this, SLOT(sendBusy()));
  banners = new Banners();
  connect(banners, SIGNAL(clicked(QPoint, QWidget*)),
          this, SLOT(bannerClicked(QPoint, QWidget*)));

  beat = new QTimer(this);
  connect(beat, SIGNAL(timeout()), this, SLOT(heartbeat()));
  beat->start(HeartbeatMs);

  // Whether the screen is locked
  QDBusConnection bus = QDBusConnection::sessionBus();
  if (bus.isConnected()) {
    bus.connect(ScreenSaverService, ScreenSaverPath, ScreenSaverInterface,
                "ActiveChanged", this, SLOT(lockChanged(bool)));
    // Plasma also answers on this path
    bus.connect(ScreenSaverService, "/org/freedesktop/ScreenSaver",
                ScreenSaverInterface, "ActiveChanged", this,
                SLOT(lockChanged(bool)));
  }
  lockPoll = new QTimer(this);
  connect(lockPoll, SIGNAL(timeout()), this, SLOT(askLock()));
  lockPoll->start(LockPollMs);
  askLock();

  heartbeat();
}

Agent::~Agent()
{
  delete tray;
  delete banners;
  delete prompt;
}

// The notice, unless a question is already saying it
void Agent::announce()
{
  announcePending = false;
  if (locked) {
    announceOnUnlock = true;
    return;
  }
  prompt->announce(sessions, toastSeconds);
}

void Agent::disconnectSession(quint64 id)
{
  setClient(id, agent::ClientDisconnect);
}

void Agent::disconnectAll()
{
  agent::MessageWriter msg(agent::MsgDisconnectAll);
  send(msg);
}

void Agent::setClient(quint64 id, int status)
{
  std::vector<agent::ClientEntry> entries;
  agent::ClientEntry e = {id, "", (uint8_t)status, "", 0};
  entries.push_back(e);
  agent::MessageWriter msg(agent::MsgSetClients);
  agent::writeClients(msg, true, entries, false);
  send(msg);
}

void Agent::giveControl(quint64 id)
{
  agent::MessageWriter msg(agent::MsgGiveControl);
  msg.u64(id);
  send(msg);
}

void Agent::raiseMode(int mode)
{
  agent::MessageWriter msg(agent::MsgRaiseMode);
  msg.u8((uint8_t)mode);
  send(msg);
}

// A click on the banner: who to disconnect
void Agent::bannerClicked(const QPoint& pos, QWidget* banner)
{
  if (sessions.empty())
    return;
  if (sessions.size() == 1) {
    disconnectSession(sessions[0].id);
    return;
  }
  QMenu menu(banner);
  for (size_t i = 0; i < sessions.size(); i++) {
    // As the banner says it: someone without a user name is unknown
    std::string name = access::label(
      access::Identity{sessions[i].name, "", false, false});
    QAction* a = menu.addAction(tr("Disconnect %1 at %2")
      .arg(name.empty() ? tr("Unknown Remote User") :
                          QString::fromUtf8(name.c_str()))
      .arg(QString::fromUtf8(sessions[i].address.c_str())));
    a->setData((qulonglong)sessions[i].id);
  }
  menu.addSeparator();
  QAction* all = menu.addAction(tr("Disconnect all"));
  QAction* chosen = menu.exec(pos);
  if (chosen == all)
    disconnectAll();
  else if (chosen)
    disconnectSession(chosen->data().toULongLong());
}

// The banner and the tray follow who is connected; the notice announces
// someone new
void Agent::showSessions()
{
  banners->setSessions(sessions);
  if (tray)
    tray->setSessions(sessions);
  prompt->setSessions(sessions);
}

void Agent::askLock()
{
  QDBusConnection bus = QDBusConnection::sessionBus();
  if (!bus.isConnected()) {
    lockFailed();
    return;
  }
  QDBusMessage call = QDBusMessage::createMethodCall(
    ScreenSaverService, ScreenSaverPath, ScreenSaverInterface, "GetActive");
  bus.callWithCallback(call, this, SLOT(lockReply(bool)),
                       SLOT(lockFailed()), 2000);
}

void Agent::lockReply(bool active)
{
  setLocked(active);
}

void Agent::lockFailed()
{
  // Nothing says the screen is locked: ask about it as if it weren't. It
  // still has to be said once, or the server waits for it
  if (!lockKnown)
    setLocked(false);
}

void Agent::lockChanged(bool active)
{
  setLocked(active);
}

void Agent::setLocked(bool value)
{
  if (lockKnown && value == locked)
    return;
  locked = value;
  lockKnown = true;
  agent::MessageWriter msg(agent::MsgLocal);
  agent::writeLocal(msg, locked ? access::Local::Locked :
                                  access::Local::Active);
  send(msg);

  // Whoever got in while it was locked is announced now (D86); a question
  // the server asks on unlock comes a moment later and says it instead
  if (!locked && announceOnUnlock) {
    announceOnUnlock = false;
    if (!sessions.empty() && !announcePending) {
      announcePending = true;
      QTimer::singleShot(300, this, SLOT(announce()));
    }
  }
}

void Agent::heartbeat()
{
  agent::MessageWriter msg(agent::MsgRefresh);
  send(msg);
  sendBusy();
}

// The prompts the user is choosing in: their countdown waits while this
// keeps coming (every second, and at once when something is touched)
void Agent::sendBusy()
{
  std::vector<quint64> ids = prompt->busyIds();
  if (ids.empty())
    return;
  std::vector<uint64_t> list(ids.begin(), ids.end());
  agent::MessageWriter msg(agent::MsgPromptBusy);
  agent::writeBusy(msg, list);
  send(msg);
}

void Agent::answered(quint64 id, bool approve, int minutes)
{
  agent::MessageWriter msg(agent::MsgAnswer);
  msg.u64(id);
  msg.u8(approve ? 1 : 0);
  msg.u16((uint16_t)minutes);
  send(msg);
}

void Agent::send(agent::MessageWriter& msg)
{
  const std::vector<uint8_t>& d = msg.data();
  outgoing.insert(outgoing.end(), d.begin(), d.end());
  if (outgoing.size() > MaxQueued) {
    fprintf(stderr, "heraldvnc-agent: the server isn't reading\n");
    QApplication::exit(1);
    return;
  }
  writable();
}

void Agent::writable()
{
  while (!outgoing.empty()) {
    ssize_t n = ::send(fd, outgoing.data(), outgoing.size(), MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK) {
        writeNotifier->setEnabled(true);
        return;
      }
      QApplication::exit(1);
      return;
    }
    outgoing.erase(outgoing.begin(), outgoing.begin() + n);
  }
  writeNotifier->setEnabled(false);
}

void Agent::readable()
{
  uint8_t buf[4096];

  for (;;) {
    ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
    if (n < 0) {
      if (errno == EINTR)
        continue;
      if (errno == EAGAIN || errno == EWOULDBLOCK)
        return;
      QApplication::exit(1);
      return;
    }
    if (n == 0) {
      // The server is gone: so are we
      QApplication::quit();
      return;
    }

    incoming.feed(buf, n);
    agent::MessageReader msg;
    while (incoming.next(&msg))
      handle(msg);
    if (incoming.bad()) {
      fprintf(stderr, "heraldvnc-agent: malformed message\n");
      QApplication::exit(1);
      return;
    }
  }
}

void Agent::handle(agent::MessageReader& msg)
{
  switch (msg.type()) {
  case agent::MsgHello:
    {
      unsigned version = msg.u16();
      uint32_t flags = msg.u32();
      toastSeconds = msg.u8();
      bool banner = msg.u8() != 0;
      int size = msg.u8();
      if (version != agent::ProtocolVersion || !msg.ok()) {
        fprintf(stderr, "heraldvnc-agent: the server speaks version %u, "
                        "not %u\n", version, (unsigned)agent::ProtocolVersion);
        QApplication::exit(1);
        return;
      }
      prompt->setAnnounceSeconds(toastSeconds);
      banners->setSize(size);
      banners->setReserveSpace((flags & agent::PolicyBannerReserveSpace) != 0);
      banners->setEnabled(banner);
      // The tray icon is always there (D73)
      if (!tray) {
        tray = new Tray();
        connect(tray, SIGNAL(disconnectAll()), this, SLOT(disconnectAll()));
        connect(tray, SIGNAL(setClient(quint64, int)),
                this, SLOT(setClient(quint64, int)));
        connect(tray, SIGNAL(giveControl(quint64)),
                this, SLOT(giveControl(quint64)));
        connect(tray, SIGNAL(raiseMode(int)), this, SLOT(raiseMode(int)));
        tray->setSessions(sessions);
      }
      return;
    }

  case agent::MsgPrompts:
    {
      int defaultMinutes;
      std::vector<access::Prompt> prompts;
      if (!agent::readPrompts(msg, &defaultMinutes, &prompts)) {
        fprintf(stderr, "heraldvnc-agent: malformed prompts\n");
        QApplication::exit(1);
        return;
      }
      prompt->update(defaultMinutes, prompts);
      return;
    }

  case agent::MsgSessions:
    {
      std::vector<Session> now_;
      if (!agent::readSessions(msg, &now_)) {
        fprintf(stderr, "heraldvnc-agent: malformed sessions\n");
        QApplication::exit(1);
        return;
      }
      bool announce = hasNewSession(sessions, now_) && toastSeconds > 0;
      sessions = now_;
      showSessions();
      if (sessions.empty())
        announceOnUnlock = false;
      // Nobody would see it behind the lock screen: on unlock, then
      if (announce && locked) {
        announceOnUnlock = true;
        return;
      }
      // Someone waiting for an answer is announced by the prompt itself: the
      // toast is only for the rest. The prompt arrives a moment after the
      // session does, so the decision waits for it.
      if (announce && !announcePending) {
        announcePending = true;
        QTimer::singleShot(300, this, SLOT(announce()));
      }
      return;
    }

  case agent::MsgStatus:
    {
      msg.u8();
      msg.u8();
      std::string tip = msg.str();
      if (!msg.complete())
        break;
      if (tray)
        tray->setToolTip(QString::fromUtf8(tip.c_str()));
      return;
    }

  case agent::MsgAccess:
    {
      agent::AccessState st;
      if (!agent::readAccess(msg, &st))
        break;
      if (tray)
        tray->setAccess(st);
      return;
    }

  default:
    // The client list is the same as the sessions, for the tray
    return;
  }
}
