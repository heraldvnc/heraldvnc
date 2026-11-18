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

// -=- PasswordHash.h
//
// The HeraldVNC password (D76, HV-SEC-9): up to 255 characters, kept only
// as a salted PBKDF2-HMAC-SHA256 hash. The RSA-AES and TLSPlain logins
// receive the password itself inside the encrypted channel, so unlike the
// classic VNC login (an 8-byte DES key, which needs the password or its
// reversible obfuscation on the server) they can check a hash.
//
// Stored as "pbkdf2-sha256$<iterations>$<salt, hex>$<hash, hex>", so the
// work factor can rise later without breaking the ones already made.

#ifndef __RFB_PASSWORDHASH_H__
#define __RFB_PASSWORDHASH_H__

#include <string>

namespace core { class StringParameter; }

namespace rfb {

  // The server's settings: the password, and one that only lets the user
  // watch. Empty: none set, and the classic Password applies as before.
  // Not empty but not a hash: nobody can log in with it (and it is logged).
  extern core::StringParameter passwordHash;
  extern core::StringParameter readOnlyPasswordHash;

  // The longest password the RSA-AES login can carry
  static const size_t MaxHeraldPasswordLength = 255;

  // The user name with which the TLSPlain login checks the HeraldVNC
  // password (any other name is a system account)
  static const char HeraldLoginName[] = "heraldvnc";
  bool isHeraldLoginName(const char* username);

  // About a tenth of a second on a current PC: slow on purpose
  static const unsigned DefaultHashIterations = 600000;

  // A new hash with a random salt. Throws if the password is empty or too
  // long, or no random data can be had.
  std::string makePasswordHash(const char* password,
                               unsigned iterations = DefaultHashIterations);

  // Whether stored is a hash of the form above
  bool isPasswordHash(const char* stored);

  // Whether password matches stored. The comparison takes the same time
  // wherever it differs; a malformed or empty stored hash never matches.
  bool checkPasswordHash(const char* stored, const char* password);

  // The two settings as they are now. A check on another thread uses a
  // copy taken on the server's thread: the settings are reloaded on a
  // thread of their own and a string isn't safe to read meanwhile.
  struct HeraldPasswords {
    std::string full, readOnly;
  };
  HeraldPasswords currentHeraldPasswords();

  // Which of the two the password matches: 0 none, 1 the full password,
  // 2 the read-only one. Both are tried, so that the time doesn't say
  // which one exists.
  int matchHeraldPassword(const char* password, const HeraldPasswords& set);
  // The same, with the settings as they are now (server thread only)
  int matchHeraldPassword(const char* password);

  // Whether a HeraldVNC password is meant to be in use: either setting is
  // not empty. A value that isn't a valid hash still counts, and then
  // nobody gets in with it, rather than a typo quietly bringing back the
  // classic password.
  bool heraldPasswordConfigured();
  // Whether at least one of them is a valid hash
  bool heraldPasswordUsable();

}

#endif
