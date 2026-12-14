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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdint.h>
#include <string.h>
#include <stdlib.h>

#include <stdexcept>
#include <string>
#include <vector>

#include <nettle/pbkdf2.h>

#include <core/Configuration.h>
#include <core/i18n.h>

#include <rdr/RandomStream.h>
#include <rfb/PasswordHash.h>

#ifdef WIN32
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif

namespace rfb {

core::StringParameter passwordHash
("PasswordHash",
 _("The HeraldVNC password for the RSA-AES and TLSPlain logins, as a hash "
   "made by the settings tool (up to 255 characters; not the classic "
   "8-character VNC password)"), "");
core::StringParameter readOnlyPasswordHash
("ReadOnlyPasswordHash",
 _("A HeraldVNC password that only lets the user watch (RSA-AES login), "
   "as a hash made by the settings tool"), "");

static const char Prefix[] = "pbkdf2-sha256";
static const size_t SaltBytes = 16;
static const size_t HashBytes = 32;
// A hash asking for more work than this isn't one we made
static const unsigned MaxIterations = 100000000;

static const char hexDigits[] = "0123456789abcdef";

static std::string toHex(const uint8_t* data, size_t len)
{
  std::string s;
  for (size_t i = 0; i < len; i++) {
    s += hexDigits[data[i] >> 4];
    s += hexDigits[data[i] & 15];
  }
  return s;
}

static bool fromHex(const std::string& s, std::vector<uint8_t>* out)
{
  if (s.size() % 2)
    return false;
  out->clear();
  for (size_t i = 0; i < s.size(); i += 2) {
    int v[2];
    for (int j = 0; j < 2; j++) {
      char c = s[i + j];
      if (c >= '0' && c <= '9')
        v[j] = c - '0';
      else if (c >= 'a' && c <= 'f')
        v[j] = c - 'a' + 10;
      else
        return false;
    }
    out->push_back((uint8_t)(v[0] * 16 + v[1]));
  }
  return true;
}

// Without stopping at the first difference
static bool sameBytes(const uint8_t* a, const uint8_t* b, size_t len)
{
  uint8_t diff = 0;
  for (size_t i = 0; i < len; i++)
    diff |= a[i] ^ b[i];
  return diff == 0;
}

bool isHeraldLoginName(const char* username)
{
  return strcasecmp(username, HeraldLoginName) == 0;
}

std::string makePasswordHash(const char* password, unsigned iterations)
{
  size_t len = strlen(password);
  if (len == 0)
    throw std::invalid_argument(_("The password is empty"));
  if (len > MaxHeraldPasswordLength)
    throw std::invalid_argument(_("The password is too long"));
  if (iterations == 0 || iterations > MaxIterations)
    throw std::invalid_argument("Bad iteration count");

  uint8_t salt[SaltBytes], hash[HashBytes];
  rdr::RandomStream rs;
  if (!rs.hasData(sizeof(salt)))
    throw std::runtime_error(_("Failed to generate random data"));
  rs.readBytes(salt, sizeof(salt));

  pbkdf2_hmac_sha256(len, (const uint8_t*)password, iterations,
                     sizeof(salt), salt, sizeof(hash), hash);

  return std::string(Prefix) + "$" + std::to_string(iterations) + "$" +
         toHex(salt, sizeof(salt)) + "$" + toHex(hash, sizeof(hash));
}

// Splits stored into its parts; false if it isn't one of ours
static bool parse(const char* stored, unsigned* iterations,
                  std::vector<uint8_t>* salt, std::vector<uint8_t>* hash)
{
  std::string s(stored);
  std::vector<std::string> part;
  size_t start = 0, at;
  while ((at = s.find('$', start)) != std::string::npos) {
    part.push_back(s.substr(start, at - start));
    start = at + 1;
  }
  part.push_back(s.substr(start));

  if (part.size() != 4 || part[0] != Prefix)
    return false;
  if (part[1].empty() || part[1].size() > 9 ||
      part[1].find_first_not_of("0123456789") != std::string::npos)
    return false;
  unsigned long n = strtoul(part[1].c_str(), nullptr, 10);
  if (n == 0 || n > MaxIterations)
    return false;
  *iterations = (unsigned)n;
  if (!fromHex(part[2], salt) || salt->size() != SaltBytes)
    return false;
  if (!fromHex(part[3], hash) || hash->size() != HashBytes)
    return false;
  return true;
}

bool isPasswordHash(const char* stored)
{
  unsigned n;
  std::vector<uint8_t> salt, hash;
  return parse(stored, &n, &salt, &hash);
}

bool checkPasswordHash(const char* stored, const char* password)
{
  unsigned iterations;
  std::vector<uint8_t> salt, hash;
  if (!parse(stored, &iterations, &salt, &hash))
    return false;

  size_t len = strlen(password);
  if (len == 0 || len > MaxHeraldPasswordLength)
    return false;

  uint8_t got[HashBytes];
  pbkdf2_hmac_sha256(len, (const uint8_t*)password, iterations,
                     salt.size(), salt.data(), sizeof(got), got);
  return sameBytes(got, hash.data(), sizeof(got));
}

HeraldPasswords currentHeraldPasswords()
{
  HeraldPasswords p;
  p.full = (const char*)passwordHash;
  p.readOnly = (const char*)readOnlyPasswordHash;
  return p;
}

int matchHeraldPassword(const char* password, const HeraldPasswords& set)
{
  // Both, whichever is set and whichever matches
  bool full = checkPasswordHash(set.full.c_str(), password);
  bool view = checkPasswordHash(set.readOnly.c_str(), password);
  if (full)
    return 1;
  return view ? 2 : 0;
}

int matchHeraldPassword(const char* password)
{
  return matchHeraldPassword(password, currentHeraldPasswords());
}

bool heraldPasswordConfigured()
{
  return ((const char*)passwordHash)[0] ||
         ((const char*)readOnlyPasswordHash)[0];
}

bool heraldPasswordUsable()
{
  return isPasswordHash(passwordHash) || isPasswordHash(readOnlyPasswordHash);
}

}
