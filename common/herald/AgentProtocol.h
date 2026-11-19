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

// -=- AgentProtocol.h
//
// The messages between the server and the agent, the process that shows
// HeraldVNC's tray icon and windows as the signed-in user. Every message
// is a 32-bit length (of what follows), a 16-bit type and the payload,
// all little-endian. Strings are a 16-bit length and UTF-8 bytes.
//
// The server parses what the agent sends, so this is kept deliberately
// simple: fixed fields, bounded lengths, nothing that points elsewhere.
// Anything malformed ends the connection.

#ifndef __HERALD_AGENT_PROTOCOL_H__
#define __HERALD_AGENT_PROTOCOL_H__

#include <stdint.h>

#include <string>
#include <vector>

#include <herald/AccessController.h>
#include <herald/Notification.h>

namespace herald {
  namespace agent {

    const uint16_t ProtocolVersion = 4;

    // Longest message, and longest string, either side accepts
    const uint32_t MaxMessage = 64 * 1024;
    const uint16_t MaxString = 1024;
    // Most clients listed in one Clients message
    const uint16_t MaxClients = 256;
    // Most prompts one message names (the controller allows far fewer)
    const uint16_t MaxPrompts = 64;

    enum MessageType : uint16_t {
      // Server to agent
      MsgHello = 1,           // u16 version, u32 PolicyFlags, u8 toast seconds, u8 banner,
                              // u8 banner size (0-2, small to large)
      MsgStatus = 2,          // u8 inUse, u8 acceptNew, str toolTip
      MsgClients = 3,         // u8 acceptNew, u16 n, n x {u64 id, str address,
                              //   str name, u64 since, u8 ClientStatus}
      MsgSessions = 4,        // u16 n, n x {u64 id, str name, str address, u8 control}
      MsgPrompts = 5,         // u16 defaultMinutes, u16 n, n x {u64 id, str name, str address,
                              //   u8 PromptFlags, u16 secondsLeft, u16 connections}
      MsgAccess = 6,          // u8 admin mode, u8 session mode, u8 allowRaise,
                              //   u16 n, n x {u64 id, str name, str address} waiting for control

      // Agent (or a -connect / -disconnect process) to server
      MsgRefresh = 100,       // (empty) send Status and Clients again
      MsgDisconnectAll = 101, // (empty)
      MsgSetClients = 102,    // u8 acceptNew, u16 n, n x {u64 id, u8 ClientStatus}
      MsgReverseConnect = 103,// str host[::port]
      MsgAnswer = 104,        // u64 prompt, u8 approve, u16 minutes (0: default)
      MsgRaiseMode = 105,     // u8 mode: stricter than the admin's, for this session
      MsgGiveControl = 106,   // u64 id of a user waiting for control
      MsgLaunch = 107,        // u8 TrayServer::Tool, started as the user
      MsgBannerCovered = 108, // u8 covered, str program covering it
      MsgLocal = 109,         // u8 access::Local: the agent says whether the screen is locked
      MsgPromptBusy = 110     // u16 n, n x u64 prompt: the user is choosing in these (said every second)
    };

    enum PolicyFlags : uint32_t {
      PolicyDisableOptions = 1,
      PolicyDisableClose = 2,
      PolicyService = 4,
      // 8 was PolicyIndicatorOff (D20); nobody can turn the indicators off
      // any more (D73), so the bit is unused: don't reuse it
      // 16 was PolicyNoTrayIcon (ShowTrayIcon off); the tray icon can't be
      // turned off any more (D73): the bit is unused, don't reuse it
      // "Add new client" in the tray menu (ShowAddNewClient)
      PolicyShowAddClient = 32,
      // The banner is a dock window that reserves its space at the top
      // (windows move down for it); without it, an unmanaged window that
      // stays on top of everything, fullscreen windows too, and leaves
      // every window where it is
      PolicyBannerReserveSpace = 64
    };

    enum PromptFlags : uint8_t {
      PromptRequire = 1,
      PromptExpiring = 2,
      PromptPaused = 4,
      PromptHeld = 8
    };

    // The same values as ListConnInfo's status
    enum ClientStatus : uint8_t {
      ClientFullControl = 0,
      ClientViewOnly = 1,
      ClientStopped = 2,
      ClientDisconnect = 3   // in MsgSetClients; "not authenticated" in MsgClients
    };

    struct ClientEntry {
      uint64_t id;
      std::string address;
      uint8_t status;
      // MsgClients only: the name as shown (with "(unverified)"), and
      // when it connected (time(), 0 if not known)
      std::string name;
      uint64_t since;
    };

    // Builds one framed message
    class MessageWriter {
    public:
      MessageWriter(MessageType type);

      void u8(uint8_t v);
      void u16(uint16_t v);
      void u32(uint32_t v);
      void u64(uint64_t v);
      // Longer strings are cut at MaxString bytes
      void str(const std::string& s);

      // The framed bytes, ready to write
      const std::vector<uint8_t>& data();

    private:
      std::vector<uint8_t> buf;
    };

    // Reads the payload of one message. Any read past the end, or a
    // string longer than MaxString, marks it bad and returns zero/empty
    class MessageReader {
    public:
      MessageReader() : MessageReader(MsgHello, nullptr, 0) {}
      MessageReader(MessageType type, const uint8_t* data, size_t len);

      MessageType type() const { return type_; }
      uint8_t u8();
      uint16_t u16();
      uint32_t u32();
      uint64_t u64();
      std::string str();

      // The whole payload, e.g. to keep it beyond the buffer's life
      std::vector<uint8_t> payload() const {
        return std::vector<uint8_t>(data, data + len);
      }

      // True if everything read so far was there and well formed
      bool ok() const { return ok_; }
      // True if ok() and the whole payload was used
      bool complete() const { return ok_ && pos == len; }

    private:
      bool take(size_t n);

      MessageType type_;
      const uint8_t* data;
      size_t len, pos;
      bool ok_;
    };

    // Splits a byte stream into messages
    class MessageBuffer {
    public:
      MessageBuffer() : bad_(false) {}

      void feed(const uint8_t* data, size_t len);
      // The next whole message, or false if there isn't one yet. The
      // reader stays valid until the next call to feed() or next()
      bool next(MessageReader* reader);
      // True once a frame was too long or too short to be valid
      bool bad() const { return bad_; }

    private:
      std::vector<uint8_t> buf;
      size_t consumed = 0;
      bool bad_;
    };

    // The client list, both ways. These return false on a malformed or
    // oversized list.
    void writeClients(MessageWriter& w, bool acceptNew,
                      const std::vector<ClientEntry>& clients,
                      bool withAddresses);
    bool readClients(MessageReader& r, bool* acceptNew,
                     std::vector<ClientEntry>* clients,
                     bool withAddresses);

    // The questions for the local user
    void writePrompts(MessageWriter& w, int defaultMinutes,
                      const std::vector<access::Prompt>& prompts);
    bool readPrompts(MessageReader& r, int* defaultMinutes,
                     std::vector<access::Prompt>* prompts);

    // The access mode and who waits for control, for the tray
    struct AccessState {
      access::Mode admin = access::Mode::AllowUnlessRefused;
      access::Mode session = access::Mode::AllowUnlessRefused;
      bool allowRaise = false;
      std::vector<std::pair<uint64_t, access::Identity>> waiting;
    };
    void writeAccess(MessageWriter& w, const AccessState& state);
    bool readAccess(MessageReader& r, AccessState* state);

    // Which prompts the local user is working in; false on a long list
    void writeBusy(MessageWriter& w, const std::vector<uint64_t>& ids);
    bool readBusy(MessageReader& r, std::vector<uint64_t>* ids);

    // The local desktop's state as the agent sees it (Linux: the screen
    // saver's lock). False on a value outside access::Local.
    void writeLocal(MessageWriter& w, access::Local local);
    bool readLocal(MessageReader& r, access::Local* local);

    // The connected remote users, for the notifications
    void writeSessions(MessageWriter& w, const std::vector<Session>& sessions);
    bool readSessions(MessageReader& r, std::vector<Session>* sessions);

  };
};

#endif
