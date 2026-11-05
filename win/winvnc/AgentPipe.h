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

// -=- AgentPipe.h
//
// The named pipe between the server and the agent (and the -connect and
// -disconnect commands): \\.\pipe\HeraldVNC\control\<session>.
//
// Server side: only the signed-in user of the server's session may
// connect, never at low integrity, never from another machine. The
// server checks every client's session and user before it acts on
// anything the client sends, and refuses to run the channel at all if
// someone else already owns the name.
//
// Client side: the client checks that the pipe belongs to SYSTEM or an
// administrator (or to itself, for a server running as the user), so a
// process squatting the name can't feed it messages. It connects at
// identification level, so the server can't act as the user.

#ifndef __WINVNC_AGENT_PIPE_H__
#define __WINVNC_AGENT_PIPE_H__

#include <winsock2.h>
#include <windows.h>

#include <string>
#include <vector>

#include <rfb_win32/EventManager.h>
#include <rfb_win32/Handle.h>

#include <winvnc/AgentProtocol.h>

namespace winvnc {

  // The pipe name for the given session
  std::string agentPipeName(DWORD session);

  // The user SID of a token, or empty
  std::vector<uint8_t> tokenUserSid(HANDLE token);

  class AgentServer : public rfb::win32::EventHandler {
  public:
    class Handler {
    public:
      virtual ~Handler() {}
      // A verified client sent a message. On the server's thread.
      virtual void agentMessage(int client, agent::MessageReader& msg) = 0;
      // A client was verified, so it can be told the current state
      virtual void agentConnected(int client) = 0;
    };

    AgentServer(rfb::win32::EventManager* em, Handler* handler);
    ~AgentServer();

    // (Re)opens the pipe for this user (empty: nobody, only SYSTEM can
    // connect). Drops existing clients. Returns false if the name is
    // taken by someone else.
    bool start(const std::vector<uint8_t>& userSid);
    void stop();
    const std::vector<uint8_t>& user() const { return userSid; }

    // Sends to one verified client, or to all of them (client < 0).
    // A client that doesn't take the message within a second is dropped.
    void send(int client, agent::MessageWriter& msg);

    // Ends one client's connection (e.g. after a malformed message)
    void disconnect(int client);

    int clientCount() const;
    bool isRunning() const { return running; }

    void processEvent(HANDLE event) override;

  private:
    struct Instance {
      HANDLE pipe;
      rfb::win32::Handle event;
      OVERLAPPED ov;
      bool connected;
      bool verified;
      // An I/O on ov has started and not been collected
      bool pending;
      uint8_t readBuf[4096];
      agent::MessageBuffer messages;
    };

    bool createInstance(bool first);
    void listen(Instance* in);
    void read(Instance* in);
    void drop(Instance* in);
    void cancel(Instance* in);
    void closeInstance(Instance* in);
    bool verify(Instance* in);
    void listenIfNeeded();

    rfb::win32::EventManager* em;
    Handler* handler;
    std::vector<uint8_t> userSid;
    DWORD session;
    std::vector<Instance*> instances;
    rfb::win32::Handle writeEvent;
    bool running;
    bool failed;
  };

  // One connection to the server's pipe, from the agent or a command.
  // Not thread-safe: use it from one thread.
  class AgentClient {
  public:
    // requireSystem: only accept a pipe owned by SYSTEM or the
    // administrators (the agent); otherwise the user's own server is
    // accepted too (commands)
    explicit AgentClient(bool requireSystem);
    ~AgentClient();

    // Connects to this session's server; throws with a reason
    void connect();
    bool isConnected() const { return pipe != INVALID_HANDLE_VALUE; }
    void close();

    // Throws if the server is gone
    void send(agent::MessageWriter& msg);

    // Waits up to timeoutMs (INFINITE allowed) for the next message, or
    // for stopEvent if given. Returns false on timeout or stop; throws
    // if the server is gone or sent something malformed.
    bool receive(agent::MessageReader* msg, DWORD timeoutMs,
                 HANDLE stopEvent = nullptr);

  private:
    bool requireSystem;
    HANDLE pipe;
    rfb::win32::Handle readEvent, writeEvent;
    OVERLAPPED readOv;
    bool reading;
    uint8_t readBuf[4096];
    agent::MessageBuffer messages;
  };

};

#endif
