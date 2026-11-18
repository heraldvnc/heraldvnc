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

// -=- HeraldPasswordValidator.h
//
// Checks the HeraldVNC password (PasswordHash.h) the way PasswordCheck
// wants: on a thread of its own, because 600000 rounds of PBKDF2 would
// otherwise hold up the server's single thread (D76).

#ifndef __RFB_HERALDPASSWORDVALIDATOR_H__
#define __RFB_HERALDPASSWORDVALIDATOR_H__

#include <atomic>
#include <memory>

#include <string>

#include <rfb/PasswordHash.h>
#include <rfb/SSecurityPlain.h>

namespace rfb {

  class HeraldPasswordValidator : public PasswordValidator {
  public:
    // For the TLSPlain login: the user name HeraldLoginName with the full
    // password; any other name goes to inner (a system account check; may
    // be null, and is taken over)
    static HeraldPasswordValidator* forLogin(PasswordValidator* inner);

    // For the RSA-AES login's VNC password step: any user name, either of
    // the two passwords; *match says which (0 none, 1 full, 2 read-only)
    // once the check is done
    static HeraldPasswordValidator* forPassword(
      std::shared_ptr<std::atomic<int>> match);

    ~HeraldPasswordValidator() override;

  protected:
    bool validateInternal(SConnection* sc, const char* username,
                          const char* password, std::string& msg) override;

  private:
    HeraldPasswordValidator(PasswordValidator* inner,
                            std::shared_ptr<std::atomic<int>> match,
                            bool anyName);

    std::unique_ptr<PasswordValidator> inner;
    // The settings as they were when this was made (server thread)
    HeraldPasswords passwords;
    std::shared_ptr<std::atomic<int>> match;
    bool anyName;
  };

}

#endif
