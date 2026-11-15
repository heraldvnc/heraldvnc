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

// -=- LoginLimits.h
//
// How many connections may wait to log in (D58), and what happens when
// there are too many. A connection waits until it has passed the
// security handshake; one waiting for the local user to answer the
// access prompt no longer counts. Gateways (TrustedGateways, D57) bring
// in many users from one address, so they skip the per-address limit.

#ifndef __RFB_LOGINLIMITS_H__
#define __RFB_LOGINLIMITS_H__

#include <stddef.h>

#include <string>
#include <vector>

namespace rfb {

  namespace login {

    // What counts as one source: an IPv4 address, or the /64 an IPv6
    // address is in (one machine usually has a whole /64). Takes the
    // forms Socket::getPeerAddress() gives, IPv6 in brackets.
    std::string groupOf(const char* address);

    struct Waiting {
      std::string group;
      bool gateway;
    };

    enum class Verdict {
      Accept,         // let it in
      RefuseAddress,  // too many from its address already
      DropOldest,     // let it in, after dropping the oldest *drop
    };

    // What to do with a new connection from group, given those waiting
    // (oldest first)
    Verdict decide(const std::vector<Waiting>& waiting,
                   const std::string& group, bool gateway,
                   size_t maxTotal, size_t maxPerAddress, size_t* drop);

  }

}

#endif
