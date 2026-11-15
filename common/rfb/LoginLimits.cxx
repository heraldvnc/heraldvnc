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

#ifdef WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#endif

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <rfb/LoginLimits.h>

using namespace rfb::login;

std::string rfb::login::groupOf(const char* address)
{
  std::string a = address;
  struct in6_addr in6;
  char buf[64];
  const uint8_t* b;

  if (a.size() > 2 && a.front() == '[' && a.back() == ']')
    a = a.substr(1, a.size() - 2);
  if (a.find(':') == std::string::npos)
    return a;
  if (inet_pton(AF_INET6, a.c_str(), &in6) != 1)
    return a;

  b = in6.s6_addr;
  // ::ffff:a.b.c.d is an IPv4 address
  static const uint8_t mapped[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
  if (memcmp(b, mapped, sizeof(mapped)) == 0) {
    snprintf(buf, sizeof(buf), "%u.%u.%u.%u", b[12], b[13], b[14], b[15]);
    return buf;
  }

  snprintf(buf, sizeof(buf), "%x:%x:%x:%x::/64",
           (b[0] << 8) | b[1], (b[2] << 8) | b[3],
           (b[4] << 8) | b[5], (b[6] << 8) | b[7]);
  return buf;
}

Verdict rfb::login::decide(const std::vector<Waiting>& waiting,
                           const std::string& group, bool gateway,
                           size_t maxTotal, size_t maxPerAddress,
                           size_t* drop)
{
  *drop = 0;

  if (!gateway) {
    size_t same = 0;
    for (const Waiting& w : waiting) {
      if (!w.gateway && (w.group == group))
        same++;
    }
    // Refused rather than making room: one address mustn't push the
    // others out
    if (same >= maxPerAddress)
      return Verdict::RefuseAddress;
  }

  if (waiting.size() >= maxTotal) {
    // The oldest go, so a flood can't keep a real login out for long
    *drop = waiting.size() - maxTotal + 1;
    return Verdict::DropOldest;
  }

  return Verdict::Accept;
}
