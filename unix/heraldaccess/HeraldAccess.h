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

// -=- HeraldAccess.h
//
// The access modes for heraldvnc-x0 and heraldvnc-w0 (HV-APP-2...5): the
// shared herald::access::Controller decides, and a separate process, the
// agent (heraldvnc-agent), asks the local user and says whether the screen
// is locked. The agent is our child, on one end of a socketpair: no name
// for anyone to squat, and it can only be the same user.
//
// No agent, or one that stops talking, means the notifications are
// down, so remote users wait or are view-only (D46) until it's back.

#ifndef __UNIX_HERALD_ACCESS_H__
#define __UNIX_HERALD_ACCESS_H__

#include <stdint.h>
#include <sys/types.h>

#include <map>
#include <string>
#include <vector>

#include <rfb/AccessRights.h>
#include <rfb/SConnection.h>
#include <rfb/VNCServer.h>

#include <herald/AccessController.h>
#include <herald/AgentProtocol.h>
#include <herald/Notification.h>

class HeraldAccess {
public:
  explicit HeraldAccess(rfb::VNCServer* server);
  ~HeraldAccess();

  // False if the Agent parameter is "none": the old dialog then asks
  static bool enabled();

  // The SDesktop calls
  void queryConnection(rfb::SConnection* conn);
  void connectionClosed(rfb::SConnection* conn);

  // The main loop: the agent's descriptor (-1 if none), whether there is
  // something waiting to be written to it, and the calls for each
  int fd() const { return channel; }
  bool wantsWrite() const { return !outgoing.empty(); }
  void handleRead();
  void handleWrite();
  // Runs what is due; returns the milliseconds until it should run again
  int service();

private:
  static uint64_t now();

  herald::access::Config config();
  void applyAccess(const std::vector<herald::access::Action>& actions);
  rfb::AccessRights fullRightsOf(rfb::SConnection* conn);
  rfb::AccessRights viewOnlyRightsOf(rfb::SConnection* conn);

  // The agent
  std::string agentPath();
  void launchAgent();
  void agentGone(const char* why, bool reaped = false);
  void closeChannel();
  void updateIndicator();
  void queue(herald::agent::MessageWriter& msg);
  void sendHello();
  void sendPrompts();
  void sendAccess();
  void sendStatus();
  void sendClients();
  void sendSessions();
  std::vector<herald::Session> currentSessions();
  void disconnectLocally(rfb::SConnection* conn, const char* reason);
  void refreshNotifications();
  void handle(herald::agent::MessageReader& msg);
  bool flush();

  rfb::VNCServer* server;
  herald::access::Controller controller;
  herald::access::Config accessCfg;
  herald::access::Local localState;
  std::map<uint64_t, rfb::AccessRights> fullRights;

  pid_t child;
  int channel;
  herald::agent::MessageBuffer incoming;
  std::vector<uint8_t> outgoing;
  uint64_t launchedAt, heardAt;
  int failures;
  bool indicatorDownReported;

  std::vector<herald::access::Prompt> prompts;
  herald::agent::AccessState accessShown;
  bool helloSent;
  std::vector<herald::Session> sessions;
  std::map<uint64_t, uint64_t> connectedAt;
  // The agent has said whether the screen is locked
  bool lockReported;
};

#endif
