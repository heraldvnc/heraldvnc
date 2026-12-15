/* Copyright (C) 2005 Martin Koegler
 * Copyright (C) 2006 OCCAM Financial Technology
 * Copyright 2026 Mike Brady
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

#if !defined(WIN32) && !defined(__APPLE__)
#include <unistd.h>
#include <pwd.h>
#endif

#include <string.h>

#include <core/Configuration.h>
#include <core/i18n.h>
#include <core/string.h>

#include <rfb/PasswordCheck.h>
#include <rfb/SSecurityPlain.h>
#include <rfb/SConnection.h>
#include <rfb/Exception.h>
#include <rdr/InStream.h>
#ifdef HAVE_PAM
#include <rfb/UnixPasswordValidator.h>
#endif
#ifdef WIN32
#include <rfb/WinPasswdValidator.h>
#endif
#ifdef HAVE_NETTLE
#include <rfb/HeraldPasswordValidator.h>
#include <rfb/PasswordHash.h>
#endif

using namespace rfb;

core::StringListParameter PasswordValidator::plainUsers
("PlainUsers",
 _("Users permitted to access the server, by name or as @group"),
#ifdef WIN32
 // Administrators (by SID: the name depends on the language of Windows)
 // and a group of our own, which -register creates (D59)
 {"@S-1-5-32-544", "@HeraldVNC Users"});
#else
 {});
#endif

bool PasswordValidator::listedByName(const char* username)
{
  for (const char* user : plainUsers) {
    if (user[0] == '@')
      continue;
    if (strcmp(user, "*") == 0)
      return true;
#if !defined(WIN32) && !defined(__APPLE__)
    if (strcmp(user, "%u") == 0) {
      struct passwd *pw = getpwnam(username);
      if (pw && pw->pw_uid == getuid())
        return true;
    }
#endif
    // FIXME: We should compare uid, as the usernames might not be case
    //        sensitive, or have other normalisation
#ifdef WIN32
    // Windows account names aren't case sensitive
    if (_stricmp(user, username) == 0)
      return true;
#else
    if (strcmp(user, username) == 0)
      return true;
#endif
  }
  return false;
}

std::vector<std::string> PasswordValidator::listedGroups()
{
  std::vector<std::string> groups;
  for (const char* user : plainUsers) {
    if ((user[0] == '@') && user[1])
      groups.push_back(user + 1);
  }
  return groups;
}

bool PasswordValidator::validUser(const char* username)
{
  if (!username[0])
    return false;
#ifdef HAVE_NETTLE
  // The HeraldVNC password, checked by HeraldPasswordValidator (D76)
  if (isHeraldLoginName(username) && heraldPasswordConfigured())
    return true;
#endif
  return listedByName(username) || !listedGroups().empty();
}

// Clears a password, in a way the compiler won't leave out because the
// buffer isn't read again
static void wipe(char* buf, size_t len)
{
  volatile char* p = buf;
  while (len--)
    *p++ = 0;
}

SSecurityPlain::SSecurityPlain(SConnection* sc_)
  : SSecurity(sc_), checkTimer(this, &SSecurityPlain::handleCheckTimeout)
{
#ifdef WIN32
  valid = new WinPasswdValidator();
#elif defined(HAVE_PAM)
  valid = new UnixPasswordValidator();
#else
  valid = nullptr;
#endif
#ifdef HAVE_NETTLE
  // The HeraldVNC password goes with a user name of its own; the rest is
  // for the system's accounts (D76)
  if (valid || heraldPasswordConfigured())
    valid = HeraldPasswordValidator::forLogin(valid);
#endif

  state = 0;
}

SSecurityPlain::~SSecurityPlain()
{
  // Unless a check has it
  delete valid;
}

// How often to look whether the check has an answer
static const int CheckPollMs = 20;

void SSecurityPlain::handleCheckTimeout(core::Timer* /*t*/)
{
  if (check && check->done())
    sc->securityReady();
  else
    checkTimer.repeat(CheckPollMs);
}

bool SSecurityPlain::processMsg()
{
  rdr::InStream* is = sc->getInStream();
  char password[1024];

  if (!valid && (state < 3))
    throw std::logic_error("No password validator configured");

  if (state == 0) {
    if (!is->hasData(8))
      return false;

    ulen = is->readU32();
    if (ulen >= sizeof(username))
      throw auth_error(_("Username is too long"));

    plen = is->readU32();
    if (plen >= sizeof(password))
      throw auth_error(_("Password is too long"));

    state = 1;
  }

  if (state == 1) {
    if (!is->hasData(ulen + plen))
      return false;
    state = 2;
    is->readBytes((uint8_t*)username, ulen);
    is->readBytes((uint8_t*)password, plen);
    password[plen] = 0;
    username[ulen] = 0;
    // A NUL inside would cut it short, so that "admin\0x" became "admin"
    if ((strlen(username) != ulen) || (strlen(password) != plen)) {
      wipe(password, sizeof(password));
      throw auth_error(_("Authentication failed"));
    }
    plen = 0;
    // Not here: the server's one thread would wait for it
    check.reset(new PasswordCheck(valid, username, password));
    valid = nullptr;
    wipe(password, sizeof(password));
    state = 3;
    checkTimer.start(CheckPollMs);
  }

  if (state == 3) {
    if (!check->done())
      return false;
    checkTimer.stop();
    if (!check->succeeded())
      throw auth_error(_("Authentication failed"));
  }

  return true;
}

