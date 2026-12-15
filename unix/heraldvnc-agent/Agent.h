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

// -=- Agent.h
//
// The agent's end of the channel to x0vncserver: reads the questions,
// shows them, sends the answers, and every second says it's alive. It
// also watches whether the screen is locked, because x0vncserver can't
// see that (an unseen prompt would just time out).

#ifndef __HERALD_AGENT_H__
#define __HERALD_AGENT_H__

#include <stdint.h>

#include <vector>

#include <QObject>
#include <QPoint>
#include <QRect>
#include <QWidget>

#include <herald/AgentProtocol.h>
#include <herald/Notification.h>

class QSocketNotifier;
class QTimer;
class PromptWindow;
class Banners;
class Tray;

class Agent : public QObject {
  Q_OBJECT

public:
  explicit Agent(int fd);
  ~Agent();

private slots:
  void readable();
  void writable();
  void heartbeat();
  void sendBusy();
  void answered(quint64 id, bool approve, int minutes);
  void askLock();
  void lockReply(bool active);
  void lockFailed();
  void lockChanged(bool active);
  void disconnectSession(quint64 id);
  void disconnectAll();
  void setClient(quint64 id, int status);
  void giveControl(quint64 id);
  void raiseMode(int mode);
  void bannerClicked(const QPoint& pos, QWidget* banner);
  void announce();

private:
  void send(herald::agent::MessageWriter& msg);
  void handle(herald::agent::MessageReader& msg);
  void setLocked(bool locked);
  void showSessions();

  int fd;
  QSocketNotifier* readNotifier;
  QSocketNotifier* writeNotifier;
  herald::agent::MessageBuffer incoming;
  std::vector<uint8_t> outgoing;
  QTimer* beat;
  QTimer* lockPoll;
  PromptWindow* prompt;
  Banners* banners;
  Tray* tray;
  std::vector<herald::Session> sessions;
  int toastSeconds;
  bool announcePending;
  // Someone connected while the screen was locked: the notice waits for
  // the unlock, where someone can see it (D86)
  bool announceOnUnlock;
  // The last state sent, and whether anything was
  bool locked, lockKnown;
};

#endif
