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

#include <atomic>
#include <string>
#include <thread>

#include <core/LogWriter.h>

#include <rfb/PasswordCheck.h>
#include <rfb/SSecurityPlain.h>

using namespace rfb;

static core::LogWriter vlog("PasswordCheck");

struct PasswordCheck::State {
  std::unique_ptr<PasswordValidator> valid;
  std::string username, password;
  std::atomic<bool> finished;
  bool ok;
};

// In a way the compiler won't leave out
static void wipe(std::string& s)
{
  volatile char* p = &s[0];
  for (size_t i = 0; i < s.size(); i++)
    p[i] = 0;
  s.clear();
}

PasswordCheck::PasswordCheck(PasswordValidator* valid,
                             const char* username, const char* password,
                             bool checkUser)
  : state(std::make_shared<State>())
{
  state->valid.reset(valid);
  state->ok = false;
  state->finished = false;

  if (!valid || (checkUser && !PasswordValidator::validUser(username))) {
    state->finished = true;
    return;
  }

  state->username = username;
  state->password = password;

  // The thread has its own reference: the connection may be gone before
  // the answer comes
  std::shared_ptr<State> s = state;
  try {
    std::thread([s]() {
      std::string msg;
      bool ok = false;
      try {
        ok = s->valid->validateInternal(nullptr, s->username.c_str(),
                                        s->password.c_str(), msg);
      } catch (std::exception& e) {
        vlog.error("%s", e.what());
      }
      wipe(s->password);
      s->ok = ok;
      s->finished.store(true, std::memory_order_release);
    }).detach();
  } catch (std::exception& e) {
    // No thread to be had: fail, rather than check here and freeze
    vlog.error("%s", e.what());
    wipe(state->password);
    state->finished = true;
  }
}

PasswordCheck::~PasswordCheck()
{
}

bool PasswordCheck::done() const
{
  return state->finished.load(std::memory_order_acquire);
}

bool PasswordCheck::succeeded() const
{
  return done() && state->ok;
}
