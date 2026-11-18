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

#include <rfb/HeraldPasswordValidator.h>
#include <rfb/PasswordHash.h>

using namespace rfb;

HeraldPasswordValidator::HeraldPasswordValidator(
  PasswordValidator* inner_, std::shared_ptr<std::atomic<int>> match_,
  bool anyName_)
  : inner(inner_), passwords(currentHeraldPasswords()), match(match_),
    anyName(anyName_)
{
}

HeraldPasswordValidator::~HeraldPasswordValidator()
{
}

HeraldPasswordValidator* HeraldPasswordValidator::forLogin(
  PasswordValidator* inner)
{
  return new HeraldPasswordValidator(inner, nullptr, false);
}

HeraldPasswordValidator* HeraldPasswordValidator::forPassword(
  std::shared_ptr<std::atomic<int>> match)
{
  return new HeraldPasswordValidator(nullptr, match, true);
}

bool HeraldPasswordValidator::validateInternal(SConnection* sc,
                                               const char* username,
                                               const char* password,
                                               std::string& msg)
{
  if (anyName || isHeraldLoginName(username)) {
    int m = matchHeraldPassword(password, passwords);
    if (match)
      match->store(m);
    // TLSPlain has no read-only login: only the full password counts
    return anyName ? (m != 0) : (m == 1);
  }
  return inner ? inner->validate(sc, username, password, msg) : false;
}
