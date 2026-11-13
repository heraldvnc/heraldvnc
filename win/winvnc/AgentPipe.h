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
// The pipes between the server and the agent, and the -connect and
// -disconnect commands.
//
// The agent's channel is private (D46): a pipe with a random name that
// only SYSTEM may open, one instance, whose client end the server opens
// itself and hands to the agent it starts. Nothing else can connect to
// it, hold it or pretend to be either end, so only the agent can answer
// prompts, give control or change who may do what.
//
// The commands use a named pipe, \\.\pipe\HeraldVNC\control\<session>.
// Only the signed-in user of the server's session may connect, never at
// low integrity, never from another machine. The server checks every
// client's session and user before it acts on anything the client sends,
// and refuses to run the pipe at all if someone else already owns the
// name. What a command may ask for is up to the server: things that
// reduce access, mostly.
//
// Client side (commands): the client checks that the pipe belongs to
// SYSTEM or an administrator (or to itself, for a server running as the
// user), so a process squatting the name can't feed it messages. It
// connects at identification level, so the server can't act as the user.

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
      // Who sent a message, as known when it arrived (the client may
      // have gone by the time it's handled)
      struct Sender {
        bool agent;  // the agent, on its private channel
        bool admin;  // an elevated administrator, on the command pipe
      };
      // A verified client sent a message. On the server's thread.
      virtual void agentMessage(int client, const Sender& from,
                                agent::MessageReader& msg) = 0;
      // A client was verified, so it can be told the current state
      virtual void agentConnected(int client) = 0;
    };

    AgentServer(rfb::win32::EventManager* em, Handler* handler);
    ~AgentServer();

    // Starts over for this user (empty: nobody, only SYSTEM can
    // connect): drops every client, the agent's channel too, and opens
    // the command pipe. Returns false if the command pipe's name is
    // taken by someone else; the agent's channel works either way, and
    // retry() tries the command pipe again.
    bool start(const std::vector<uint8_t>& userSid);
    void retry();
    bool commandPipeUp() const { return listening; }
    void stop();
    const std::vector<uint8_t>& user() const { return userSid; }

    // Opens the agent's private channel and returns the end to hand to
    // the agent, inheritable; close it once the agent has started. An
    // earlier channel is closed. INVALID_HANDLE_VALUE on failure.
    HANDLE openChannel();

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
      // The handler has heard of it
      bool greeted;
      // The agent's private channel
      bool trusted;
      // A private channel that has ended: never used again
      bool dead;
      // An elevated administrator
      bool admin;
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
    Instance* newInstance(HANDLE pipe);
    void listenIfNeeded();

    rfb::win32::EventManager* em;
    Handler* handler;
    std::vector<uint8_t> userSid;
    DWORD session;
    std::vector<Instance*> instances;
    rfb::win32::Handle writeEvent;
    bool running;
    bool listening;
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
    // Uses a channel handle the server handed us; throws if it isn't one
    void attach(HANDLE channel);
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
