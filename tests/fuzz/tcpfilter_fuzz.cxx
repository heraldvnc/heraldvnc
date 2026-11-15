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

// The Hosts filter's entries, as an administrator (or a script) writes
// them: parsePattern() must refuse or accept every input without
// misbehaving, and an accepted entry, printed by patternToStr() and parsed
// again, must come back the same.

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

#include <network/TcpSocket.h>

static bool sameAddress(const network::vnc_sockaddr_t& a,
                        const network::vnc_sockaddr_t& b)
{
  if (a.u.sa.sa_family != b.u.sa.sa_family)
    return false;
  switch (a.u.sa.sa_family) {
  case AF_INET:
    return a.u.sin.sin_addr.s_addr == b.u.sin.sin_addr.s_addr;
  case AF_INET6:
    return memcmp(&a.u.sin6.sin6_addr, &b.u.sin6.sin6_addr,
                  sizeof(a.u.sin6.sin6_addr)) == 0;
  default:
    return true;
  }
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size)
{
  std::string entry((const char*)data, size);
  network::TcpFilter::Pattern p, again;

  // A NUL ends a registry string anyway
  entry = entry.c_str();
  try {
    p = network::TcpFilter::parsePattern(entry.c_str());
  } catch (std::exception&) {
    return 0;
  }

  std::string printed = network::TcpFilter::patternToStr(p);
  try {
    again = network::TcpFilter::parsePattern(printed.c_str());
  } catch (std::exception& e) {
    fprintf(stderr, "\"%s\" printed as \"%s\", which doesn't parse: %s\n",
            entry.c_str(), printed.c_str(), e.what());
    abort();
  }
  if ((again.action != p.action) || (again.prefixlen != p.prefixlen) ||
      !sameAddress(again.address, p.address)) {
    fprintf(stderr, "\"%s\" printed as \"%s\", which parses differently\n",
            entry.c_str(), printed.c_str());
    abort();
  }
  return 0;
}
