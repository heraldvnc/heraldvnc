/* Copyright (C) 2005 Martin Koegler
 * Copyright (C) 2006 OCCAM Financial Technology
 * Copyright (C) 2010 TigerVNC Team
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
#ifndef __RFB_SSECURITYPLAIN_H__
#define __RFB_SSECURITYPLAIN_H__

#include <rfb/Security.h>
#include <rfb/SSecurity.h>

#include <memory>
#include <string>
#include <vector>

#include <core/Timer.h>

namespace core { class StringListParameter; }

namespace rfb {

  class PasswordCheck;

  class PasswordValidator {
  public:
    bool validate(SConnection* sc,
                  const char *username,
                  const char *password,
                  std::string &msg)
      { return validUser(username) ? validateInternal(sc, username, password, msg) : false; }
    static core::StringListParameter plainUsers;

    virtual ~PasswordValidator() { }

  protected:
    // Runs it on a thread of its own
    friend class PasswordCheck;

    // Checks the password, and if the user isn't listed by name, that it
    // is in one of the listed groups
    virtual bool validateInternal(SConnection* sc,
                                  const char *username,
                                  const char *password,
                                  std::string &msg) = 0;
    // Whether username may log in at all: listed by name ("*" and "%u"
    // count), or some group is listed, which can only be checked once
    // the user has logged in
    static bool validUser(const char* username);
    // Listed by name: no group needed
    static bool listedByName(const char* username);
    // The groups listed as "@group" (a name, or on Windows a SID such as
    // S-1-5-32-544), without the @
    static std::vector<std::string> listedGroups();
  };

  class SSecurityPlain : public SSecurity {
  public:
    SSecurityPlain(SConnection* sc);
    bool processMsg() override;
    int getType() const override { return secTypePlain; };
    const char* getUserName() const override { return username; }

    virtual ~SSecurityPlain();

  private:
    void handleCheckTimeout(core::Timer* t);

    PasswordValidator* valid;
    unsigned int ulen, plen, state;
    char username[1024];
    std::unique_ptr<PasswordCheck> check;
    core::MethodTimer<SSecurityPlain> checkTimer;
  };

}
#endif

