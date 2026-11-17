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

// libFuzzer target for the agent pipe's message parser (HV-SEC-4): the
// server parses what any of the signed-in user's processes sends. The
// parser is plain C++, so this builds and runs on Linux; see README.

#include <stddef.h>
#include <stdint.h>

#include <herald/AgentProtocol.h>

using namespace herald::agent;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
  MessageBuffer buffer;
  MessageReader msg;
  size_t pos = 0;

  // The first byte picks how the stream is split up, as a pipe might
  // deliver it in pieces
  size_t chunk = size ? (data[0] % 17) + 1 : 1;
  if (size)
    pos = 1;

  while (pos < size) {
    size_t n = size - pos < chunk ? size - pos : chunk;
    buffer.feed(data + pos, n);
    pos += n;

    while (buffer.next(&msg)) {
      bool acceptNew;
      int minutes;
      std::vector<ClientEntry> clients;
      std::vector<herald::Session> sessions;
      std::vector<herald::access::Prompt> prompts;
      AccessState access;

      // Everything either side might do with it
      MessageReader r = msg;
      switch (msg.type() % 9) {
      case 0: readClients(r, &acceptNew, &clients, true); break;
      case 1: readClients(r, &acceptNew, &clients, false); break;
      case 2: readSessions(r, &sessions); break;
      case 3: readPrompts(r, &minutes, &prompts); break;
      case 4: readAccess(r, &access); break;
      case 8: { std::vector<uint64_t> ids; readBusy(r, &ids); break; }
      case 7: { herald::access::Local l; readLocal(r, &l); break; }
      case 5: r.u64(); r.u8(); r.u16(); r.complete(); break;
      default: r.str(); r.str(); r.complete(); break;
      }
    }
    if (buffer.bad())
      break;
  }
  return 0;
}
