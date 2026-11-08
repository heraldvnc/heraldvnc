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

// -=- Policy.h
//
// Settings the organisation sets under HKLM\SOFTWARE\Policies\HeraldVNC\Server
// and that the settings tool can't change (D20).

#ifndef __WINVNC_POLICY_H__
#define __WINVNC_POLICY_H__

#include <string>

namespace winvnc {

  // Missing: not set. Invalid: set, but of the wrong type or size (e.g.
  // REG_SZ "1" for a DWORD policy, or a 2-byte REG_DWORD), so it must
  // not quietly count as "not set" where that would be weaker.
  enum class PolicyRead { Missing, Found, Invalid };

  PolicyRead readPolicyString(const char* name, std::string* value);
  PolicyRead readPolicyDword(const char* name, unsigned long* value);

  // A usable policy value, if the organisation set one. An invalid one is
  // logged and counts as not set.
  bool policyString(const char* name, std::string* value);
  bool policyDword(const char* name, unsigned long* value);

  // DisableIndicator (DWORD, non-zero): no toast, no banner, no blinking
  // tray icon while someone is connected. The tray and the logs still
  // record every connection (HV-NOT-4).
  bool indicatorDisabledByPolicy();

};

#endif
