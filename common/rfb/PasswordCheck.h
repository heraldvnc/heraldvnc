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

// -=- PasswordCheck.h
//
// A user name and password checked on a thread of their own. PAM can take
// seconds (pam_unix waits two after a wrong password, network modules
// longer), LogonUser too, and the server has a single thread for every
// connection: checked there, each attempt froze everyone else.

#ifndef __RFB_PASSWORDCHECK_H__
#define __RFB_PASSWORDCHECK_H__

#include <memory>

namespace rfb {

  class PasswordValidator;

  class PasswordCheck {
  public:
    // Takes over valid. The user is checked against PlainUsers here and
    // now; the password, if that passes, on a thread.
    // checkUser false: the validator decides who may log in by itself (the
    // HeraldVNC password, which any user name may go with)
    PasswordCheck(PasswordValidator* valid, const char* username,
                  const char* password, bool checkUser = true);
    // Doesn't wait: an unfinished check ends on its own
    ~PasswordCheck();

    bool done() const;
    // Once done()
    bool succeeded() const;

  private:
    struct State;
    std::shared_ptr<State> state;
  };

}

#endif
