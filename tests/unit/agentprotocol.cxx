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

#include <gtest/gtest.h>

#include <herald/AgentProtocol.h>

using namespace herald::agent;

static std::vector<uint8_t> frame(uint32_t len, uint16_t type,
                                  std::vector<uint8_t> payload = {})
{
  std::vector<uint8_t> v = {
    (uint8_t)len, (uint8_t)(len >> 8), (uint8_t)(len >> 16),
    (uint8_t)(len >> 24), (uint8_t)type, (uint8_t)(type >> 8)
  };
  v.insert(v.end(), payload.begin(), payload.end());
  return v;
}

TEST(AgentProtocol, roundTrip)
{
  MessageWriter w(MsgStatus);
  w.u8(1);
  w.u16(0xbeef);
  w.u32(0x12345678);
  w.u64(0x0123456789abcdefULL);
  w.str("hello");

  MessageBuffer b;
  MessageReader r;
  b.feed(w.data().data(), w.data().size());
  ASSERT_TRUE(b.next(&r));
  EXPECT_EQ(r.type(), MsgStatus);
  EXPECT_EQ(r.u8(), 1);
  EXPECT_EQ(r.u16(), 0xbeef);
  EXPECT_EQ(r.u32(), 0x12345678u);
  EXPECT_EQ(r.u64(), 0x0123456789abcdefULL);
  EXPECT_EQ(r.str(), "hello");
  EXPECT_TRUE(r.complete());
  EXPECT_FALSE(b.next(&r));
}

TEST(AgentProtocol, splitAcrossFeeds)
{
  MessageWriter w(MsgReverseConnect);
  w.str("viewer.example::5500");
  std::vector<uint8_t> bytes = w.data();

  MessageBuffer b;
  MessageReader r;
  for (size_t i = 0; i < bytes.size() - 1; i++) {
    b.feed(&bytes[i], 1);
    EXPECT_FALSE(b.next(&r));
  }
  b.feed(&bytes.back(), 1);
  ASSERT_TRUE(b.next(&r));
  EXPECT_EQ(r.str(), "viewer.example::5500");
  EXPECT_TRUE(r.complete());
}

TEST(AgentProtocol, severalInOneFeed)
{
  std::vector<uint8_t> bytes;
  for (int i = 0; i < 3; i++) {
    MessageWriter w(MsgRefresh);
    bytes.insert(bytes.end(), w.data().begin(), w.data().end());
  }

  MessageBuffer b;
  MessageReader r;
  b.feed(bytes.data(), bytes.size());
  for (int i = 0; i < 3; i++) {
    ASSERT_TRUE(b.next(&r));
    EXPECT_EQ(r.type(), MsgRefresh);
    EXPECT_TRUE(r.complete());
  }
  EXPECT_FALSE(b.next(&r));
}

TEST(AgentProtocol, badLengths)
{
  MessageReader r;

  // Shorter than the type field
  MessageBuffer tooShort;
  std::vector<uint8_t> a = frame(1, MsgRefresh);
  tooShort.feed(a.data(), a.size());
  EXPECT_FALSE(tooShort.next(&r));
  EXPECT_TRUE(tooShort.bad());

  // Longer than allowed: refused before waiting for the bytes
  MessageBuffer tooLong;
  std::vector<uint8_t> c = frame(MaxMessage + 1, MsgRefresh);
  tooLong.feed(c.data(), c.size());
  EXPECT_FALSE(tooLong.next(&r));
  EXPECT_TRUE(tooLong.bad());
}

TEST(AgentProtocol, truncatedPayload)
{
  // A string that claims more bytes than the message has
  std::vector<uint8_t> f = frame(2 + 2 + 3, MsgReverseConnect,
                                 {10, 0, 'a', 'b', 'c'});
  MessageBuffer b;
  MessageReader r;
  b.feed(f.data(), f.size());
  ASSERT_TRUE(b.next(&r));
  EXPECT_EQ(r.str(), "");
  EXPECT_FALSE(r.ok());
  // Further reads stay bad
  EXPECT_EQ(r.u8(), 0);
  EXPECT_FALSE(r.complete());
}

TEST(AgentProtocol, stringTooLong)
{
  std::vector<uint8_t> payload = {(uint8_t)(MaxString + 1),
                                  (uint8_t)((MaxString + 1) >> 8)};
  payload.resize(2 + MaxString + 1, 'x');
  std::vector<uint8_t> f = frame(2 + payload.size(), MsgReverseConnect,
                                 payload);
  MessageBuffer b;
  MessageReader r;
  b.feed(f.data(), f.size());
  ASSERT_TRUE(b.next(&r));
  EXPECT_EQ(r.str(), "");
  EXPECT_FALSE(r.ok());

  // The writer cuts long strings instead
  MessageWriter w(MsgReverseConnect);
  w.str(std::string(MaxString + 10, 'y'));
  MessageBuffer b2;
  b2.feed(w.data().data(), w.data().size());
  ASSERT_TRUE(b2.next(&r));
  EXPECT_EQ(r.str().size(), MaxString);
  EXPECT_TRUE(r.complete());
}

TEST(AgentProtocol, clients)
{
  std::vector<ClientEntry> in = {
    {1, "192.0.2.1::5000", ClientFullControl, "vnctest", 1794800000},
    {0xffffffffffULL, "198.51.100.7::6000", ClientViewOnly,
     "IT Helpdesk (unverified)", 0},
  };
  MessageWriter w(MsgClients);
  writeClients(w, true, in, true);

  MessageBuffer b;
  MessageReader r;
  b.feed(w.data().data(), w.data().size());
  ASSERT_TRUE(b.next(&r));

  bool acceptNew;
  std::vector<ClientEntry> out;
  ASSERT_TRUE(readClients(r, &acceptNew, &out, true));
  EXPECT_TRUE(acceptNew);
  ASSERT_EQ(out.size(), 2u);
  EXPECT_EQ(out[1].id, 0xffffffffffULL);
  EXPECT_EQ(out[1].address, "198.51.100.7::6000");
  EXPECT_EQ(out[1].status, ClientViewOnly);
  EXPECT_EQ(out[0].name, "vnctest");
  EXPECT_EQ(out[0].since, 1794800000u);
  EXPECT_EQ(out[1].name, "IT Helpdesk (unverified)");
}

TEST(AgentProtocol, clientsRejected)
{
  bool acceptNew;
  std::vector<ClientEntry> out;
  MessageReader r;

  // More entries than allowed
  {
    std::vector<uint8_t> f = frame(2 + 3, MsgSetClients,
                                   {0, (uint8_t)(MaxClients + 1),
                                    (uint8_t)((MaxClients + 1) >> 8)});
    MessageBuffer b;
    b.feed(f.data(), f.size());
    ASSERT_TRUE(b.next(&r));
    EXPECT_FALSE(readClients(r, &acceptNew, &out, false));
  }

  // An unknown status
  {
    std::vector<uint8_t> f = frame(2 + 3 + 9, MsgSetClients,
                                   {0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 9});
    MessageBuffer b;
    b.feed(f.data(), f.size());
    ASSERT_TRUE(b.next(&r));
    EXPECT_FALSE(readClients(r, &acceptNew, &out, false));
  }

  // Bytes left over
  {
    std::vector<uint8_t> f = frame(2 + 3 + 1, MsgSetClients, {0, 0, 0, 7});
    MessageBuffer b;
    b.feed(f.data(), f.size());
    ASSERT_TRUE(b.next(&r));
    EXPECT_FALSE(readClients(r, &acceptNew, &out, false));
  }
}

TEST(AgentProtocol, sessions)
{
  std::vector<herald::Session> in = {
    {7, "alice", "192.0.2.1", true},
    {8, "", "198.51.100.7", false},
  };
  MessageWriter w(MsgSessions);
  writeSessions(w, in);

  MessageBuffer b;
  MessageReader r;
  b.feed(w.data().data(), w.data().size());
  ASSERT_TRUE(b.next(&r));

  std::vector<herald::Session> out;
  ASSERT_TRUE(readSessions(r, &out));
  EXPECT_EQ(out, in);

  // Truncated: the second session's control byte is missing
  std::vector<uint8_t> cut(w.data().begin(), w.data().end() - 1);
  cut[0] -= 1;
  MessageBuffer b2;
  b2.feed(cut.data(), cut.size());
  ASSERT_TRUE(b2.next(&r));
  EXPECT_FALSE(readSessions(r, &out));
}

TEST(AgentProtocol, prompts)
{
  std::vector<herald::access::Prompt> in = {
    {3, {"alice", "192.0.2.1", false, false}, 2, true, false, 25, false, false},
    {4, {"", "198.51.100.7", false, false}, 1, false, false, 7, true, false},
  };
  MessageWriter w(MsgPrompts);
  writePrompts(w, 60, in);

  MessageBuffer b;
  MessageReader r;
  b.feed(w.data().data(), w.data().size());
  ASSERT_TRUE(b.next(&r));

  int minutes;
  std::vector<herald::access::Prompt> out;
  ASSERT_TRUE(readPrompts(r, &minutes, &out));
  EXPECT_EQ(minutes, 60);
  ASSERT_EQ(out.size(), 2u);
  EXPECT_EQ(out[0].id, 3u);
  EXPECT_EQ(out[0].who.user, "alice");
  EXPECT_EQ(out[0].connections, 2);
  EXPECT_TRUE(out[0].require);
  EXPECT_EQ(out[1].secondsLeft, 7);
  EXPECT_TRUE(out[1].paused);
  EXPECT_FALSE(out[1].require);
}

TEST(AgentProtocol, access)
{
  AccessState in;
  in.admin = herald::access::Mode::AllowUnlessRefused;
  in.session = herald::access::Mode::RequireReject;
  in.allowRaise = true;
  in.waiting.push_back({9, {"alice", "192.0.2.1", false, false}});
  MessageWriter w(MsgAccess);
  writeAccess(w, in);

  MessageBuffer b;
  MessageReader r;
  b.feed(w.data().data(), w.data().size());
  ASSERT_TRUE(b.next(&r));
  AccessState out;
  ASSERT_TRUE(readAccess(r, &out));
  EXPECT_EQ(out.admin, in.admin);
  EXPECT_EQ(out.session, in.session);
  EXPECT_TRUE(out.allowRaise);
  ASSERT_EQ(out.waiting.size(), 1u);
  EXPECT_EQ(out.waiting[0].first, 9u);
  EXPECT_EQ(out.waiting[0].second.user, "alice");

  // A mode that doesn't exist
  std::vector<uint8_t> f = frame(2 + 5, MsgAccess, {9, 2, 1, 0, 0});
  MessageBuffer b2;
  b2.feed(f.data(), f.size());
  ASSERT_TRUE(b2.next(&r));
  EXPECT_FALSE(readAccess(r, &out));
}

TEST(AgentProtocol, local)
{
  for (int v = 0; v <= (int)herald::access::Local::SecureDesktop; v++) {
    MessageWriter w(MsgLocal);
    writeLocal(w, (herald::access::Local)v);
    MessageBuffer b;
    MessageReader r;
    b.feed(w.data().data(), w.data().size());
    ASSERT_TRUE(b.next(&r));
    EXPECT_EQ(r.type(), MsgLocal);
    herald::access::Local out = herald::access::Local::Active;
    ASSERT_TRUE(readLocal(r, &out));
    EXPECT_EQ((int)out, v);
  }

  // A state that doesn't exist, an empty message and a long one
  std::vector<std::vector<uint8_t>> bad = {{9}, {}, {0, 0}};
  for (const std::vector<uint8_t>& payload : bad) {
    std::vector<uint8_t> f = frame(2 + payload.size(), MsgLocal, payload);
    MessageBuffer b;
    MessageReader r;
    b.feed(f.data(), f.size());
    ASSERT_TRUE(b.next(&r));
    herald::access::Local out = herald::access::Local::Active;
    EXPECT_FALSE(readLocal(r, &out));
  }
}

TEST(AgentProtocol, busy)
{
  std::vector<uint64_t> in = {3, 7};
  MessageWriter w(MsgPromptBusy);
  writeBusy(w, in);
  MessageBuffer b;
  MessageReader r;
  b.feed(w.data().data(), w.data().size());
  ASSERT_TRUE(b.next(&r));
  EXPECT_EQ(r.type(), MsgPromptBusy);
  std::vector<uint64_t> out;
  ASSERT_TRUE(readBusy(r, &out));
  EXPECT_EQ(out, in);

  // Too many, and a list that is cut short
  std::vector<uint8_t> many = frame(2 + 2, MsgPromptBusy, {0xff, 0xff});
  MessageBuffer b2;
  b2.feed(many.data(), many.size());
  ASSERT_TRUE(b2.next(&r));
  EXPECT_FALSE(readBusy(r, &out));
  std::vector<uint8_t> shortList = frame(2 + 2 + 3, MsgPromptBusy, {1, 0, 1, 2, 3});
  MessageBuffer b3;
  b3.feed(shortList.data(), shortList.size());
  ASSERT_TRUE(b3.next(&r));
  EXPECT_FALSE(readBusy(r, &out));
}

TEST(AgentProtocol, promptsCarryTheHold)
{
  std::vector<herald::access::Prompt> in = {
    {5, {"alice", "192.0.2.1", false, false}, 1, true, false, 20, true, true}
  };
  MessageWriter w(MsgPrompts);
  writePrompts(w, 60, in);
  MessageBuffer b;
  MessageReader r;
  b.feed(w.data().data(), w.data().size());
  ASSERT_TRUE(b.next(&r));
  int minutes;
  std::vector<herald::access::Prompt> out;
  ASSERT_TRUE(readPrompts(r, &minutes, &out));
  ASSERT_EQ(out.size(), 1u);
  EXPECT_TRUE(out[0].held);
  EXPECT_TRUE(out[0].paused);
}
