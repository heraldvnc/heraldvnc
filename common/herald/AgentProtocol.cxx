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

// -=- AgentProtocol.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>

#include <herald/AgentProtocol.h>

using namespace herald::agent;

// Length (4) + type (2)
static const size_t HeaderSize = 6;

MessageWriter::MessageWriter(MessageType type)
{
  buf.resize(4);
  u16(type);
}

void MessageWriter::u8(uint8_t v)
{
  buf.push_back(v);
}

void MessageWriter::u16(uint16_t v)
{
  u8(v & 0xff);
  u8(v >> 8);
}

void MessageWriter::u32(uint32_t v)
{
  u16(v & 0xffff);
  u16(v >> 16);
}

void MessageWriter::u64(uint64_t v)
{
  u32(v & 0xffffffff);
  u32(v >> 32);
}

void MessageWriter::str(const std::string& s)
{
  size_t len = s.size() < MaxString ? s.size() : MaxString;
  u16(len);
  buf.insert(buf.end(), s.begin(), s.begin() + len);
}

const std::vector<uint8_t>& MessageWriter::data()
{
  uint32_t len = buf.size() - 4;
  buf[0] = len & 0xff;
  buf[1] = (len >> 8) & 0xff;
  buf[2] = (len >> 16) & 0xff;
  buf[3] = len >> 24;
  return buf;
}

MessageReader::MessageReader(MessageType t, const uint8_t* d, size_t l)
  : type_(t), data(d), len(l), pos(0), ok_(true)
{
}

bool MessageReader::take(size_t n)
{
  if (!ok_ || (len - pos) < n) {
    ok_ = false;
    return false;
  }
  return true;
}

uint8_t MessageReader::u8()
{
  if (!take(1))
    return 0;
  return data[pos++];
}

uint16_t MessageReader::u16()
{
  uint16_t lo = u8();
  return lo | (uint16_t)(u8() << 8);
}

uint32_t MessageReader::u32()
{
  uint32_t lo = u16();
  return lo | ((uint32_t)u16() << 16);
}

uint64_t MessageReader::u64()
{
  uint64_t lo = u32();
  return lo | ((uint64_t)u32() << 32);
}

std::string MessageReader::str()
{
  uint16_t n = u16();
  if (n > MaxString)
    ok_ = false;
  if (!take(n))
    return std::string();
  std::string s((const char*)data + pos, n);
  pos += n;
  return s;
}

void MessageBuffer::feed(const uint8_t* data, size_t len)
{
  // Drop what earlier calls to next() have handed out
  buf.erase(buf.begin(), buf.begin() + consumed);
  consumed = 0;
  buf.insert(buf.end(), data, data + len);
}

bool MessageBuffer::next(MessageReader* reader)
{
  const uint8_t* p;
  uint32_t len;

  if (bad_ || (buf.size() - consumed) < HeaderSize)
    return false;

  p = buf.data() + consumed;
  len = p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
  if ((len < 2) || (len > MaxMessage)) {
    bad_ = true;
    return false;
  }
  if ((buf.size() - consumed - 4) < len)
    return false;

  *reader = MessageReader((MessageType)(p[4] | (p[5] << 8)),
                          p + HeaderSize, len - 2);
  consumed += 4 + len;
  return true;
}

void herald::agent::writeClients(MessageWriter& w, bool acceptNew,
                                 const std::vector<ClientEntry>& clients,
                                 bool withAddresses)
{
  size_t n = clients.size() < MaxClients ? clients.size() : MaxClients;

  w.u8(acceptNew);
  w.u16(n);
  for (size_t i = 0; i < n; i++) {
    w.u64(clients[i].id);
    if (withAddresses) {
      w.str(clients[i].address);
      w.str(clients[i].name);
      w.u64(clients[i].since);
    }
    w.u8(clients[i].status);
  }
}

bool herald::agent::readClients(MessageReader& r, bool* acceptNew,
                                std::vector<ClientEntry>* clients,
                                bool withAddresses)
{
  uint16_t n;

  *acceptNew = r.u8() != 0;
  n = r.u16();
  if (!r.ok() || (n > MaxClients))
    return false;

  clients->clear();
  for (uint16_t i = 0; i < n; i++) {
    ClientEntry e;
    e.id = r.u64();
    e.since = 0;
    if (withAddresses) {
      e.address = r.str();
      e.name = r.str();
      e.since = r.u64();
    }
    e.status = r.u8();
    if (!r.ok() || (e.status > ClientDisconnect))
      return false;
    clients->push_back(e);
  }

  return r.complete();
}

void herald::agent::writeSessions(MessageWriter& w,
                                  const std::vector<Session>& sessions)
{
  size_t n = sessions.size() < MaxClients ? sessions.size() : MaxClients;

  w.u16(n);
  for (size_t i = 0; i < n; i++) {
    w.u64(sessions[i].id);
    w.str(sessions[i].name);
    w.str(sessions[i].address);
    w.u8(sessions[i].control);
  }
}

bool herald::agent::readSessions(MessageReader& r,
                                 std::vector<Session>* sessions)
{
  uint16_t n = r.u16();
  if (!r.ok() || (n > MaxClients))
    return false;

  sessions->clear();
  for (uint16_t i = 0; i < n; i++) {
    Session s;
    s.id = r.u64();
    s.name = r.str();
    s.address = r.str();
    s.control = r.u8() != 0;
    if (!r.ok())
      return false;
    sessions->push_back(s);
  }

  return r.complete();
}

void herald::agent::writePrompts(MessageWriter& w, int defaultMinutes,
                                 const std::vector<access::Prompt>& prompts)
{
  size_t n = prompts.size() < MaxClients ? prompts.size() : MaxClients;

  w.u16(defaultMinutes);
  w.u16(n);
  for (size_t i = 0; i < n; i++) {
    const access::Prompt& p = prompts[i];
    w.u64(p.id);
    w.str(p.who.user);
    w.str(p.who.address);
    w.u8((p.require ? PromptRequire : 0) | (p.expiring ? PromptExpiring : 0) |
         (p.paused ? PromptPaused : 0) | (p.held ? PromptHeld : 0));
    w.u16(p.secondsLeft < 0 ? 0 : (p.secondsLeft > 65535 ? 65535 :
                                   p.secondsLeft));
    w.u16(p.connections);
  }
}

bool herald::agent::readPrompts(MessageReader& r, int* defaultMinutes,
                                std::vector<access::Prompt>* prompts)
{
  *defaultMinutes = r.u16();
  uint16_t n = r.u16();
  if (!r.ok() || (n > MaxClients))
    return false;

  prompts->clear();
  for (uint16_t i = 0; i < n; i++) {
    access::Prompt p;
    p.id = r.u64();
    p.who.user = r.str();
    p.who.address = r.str();
    uint8_t flags = r.u8();
    p.require = flags & PromptRequire;
    p.expiring = flags & PromptExpiring;
    p.paused = flags & PromptPaused;
    p.held = flags & PromptHeld;
    p.secondsLeft = r.u16();
    p.connections = r.u16();
    if (!r.ok())
      return false;
    prompts->push_back(p);
  }

  return r.complete();
}

void herald::agent::writeAccess(MessageWriter& w, const AccessState& state)
{
  size_t n = state.waiting.size() < MaxClients ? state.waiting.size() :
             MaxClients;

  w.u8((uint8_t)state.admin);
  w.u8((uint8_t)state.session);
  w.u8(state.allowRaise);
  w.u16(n);
  for (size_t i = 0; i < n; i++) {
    w.u64(state.waiting[i].first);
    w.str(state.waiting[i].second.user);
    w.str(state.waiting[i].second.address);
  }
}

bool herald::agent::readAccess(MessageReader& r, AccessState* state)
{
  uint8_t admin = r.u8(), session = r.u8();
  state->allowRaise = r.u8() != 0;
  uint16_t n = r.u16();
  if (!r.ok() || (admin > (uint8_t)access::Mode::RequireReject) ||
      (session > (uint8_t)access::Mode::RequireReject) || (n > MaxClients))
    return false;
  state->admin = (access::Mode)admin;
  state->session = (access::Mode)session;

  state->waiting.clear();
  for (uint16_t i = 0; i < n; i++) {
    uint64_t id = r.u64();
    access::Identity who = {};
    who.user = r.str();
    who.address = r.str();
    if (!r.ok())
      return false;
    state->waiting.push_back({id, who});
  }
  return r.complete();
}

void herald::agent::writeLocal(MessageWriter& w, access::Local local)
{
  w.u8((uint8_t)local);
}

bool herald::agent::readLocal(MessageReader& r, access::Local* local)
{
  uint8_t v = r.u8();
  if (!r.complete() || v > (uint8_t)access::Local::SecureDesktop)
    return false;
  *local = (access::Local)v;
  return true;
}

void herald::agent::writeBusy(MessageWriter& w,
                              const std::vector<uint64_t>& ids)
{
  size_t n = ids.size() < MaxPrompts ? ids.size() : MaxPrompts;
  w.u16((uint16_t)n);
  for (size_t i = 0; i < n; i++)
    w.u64(ids[i]);
}

bool herald::agent::readBusy(MessageReader& r, std::vector<uint64_t>* ids)
{
  uint16_t n = r.u16();
  if (!r.ok() || n > MaxPrompts)
    return false;
  ids->clear();
  for (uint16_t i = 0; i < n; i++) {
    ids->push_back(r.u64());
    if (!r.ok())
      return false;
  }
  return r.complete();
}
