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

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

#include <QApplication>
#include <QSocketNotifier>
#include <QTimer>
#include <QtDBus/QtDBus>

#include "Agent.h"
#include "PromptWindow.h"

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
    lockPoll(nullptr), prompt(nullptr), locked(false), lockKnown(false)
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
  delete prompt;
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
}

void Agent::heartbeat()
{
  agent::MessageWriter msg(agent::MsgRefresh);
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
      if (version != agent::ProtocolVersion) {
        fprintf(stderr, "heraldvnc-agent: the server speaks version %u, "
                        "not %u\n", version, (unsigned)agent::ProtocolVersion);
        QApplication::exit(1);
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

  default:
    // The status, the clients and the rest are for the tray (L3)
    return;
  }
}
