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

// -=- PromptWindow.h
//
// Asks the local user about remote users (HV-APP-2...5, 17): one window
// listing everyone waiting, each with Approve and Refuse, a countdown, and
// for Require Authorization the approval period (15 minutes to 4 hours, or
// a custom one up to 24 hours). It never takes the keyboard focus, so
// someone typing can't answer it by accident.
//
// The agent shows it on the user's desktop. The SYSTEM server shows it
// itself on the lock and logon screens (onInputDesktop).

#ifndef __WINVNC_PROMPT_WINDOW_H__
#define __WINVNC_PROMPT_WINDOW_H__

#include <winsock2.h>
#include <windows.h>

#include <mutex>
#include <thread>
#include <vector>

#include <winvnc/AccessController.h>

namespace winvnc {

  class PromptWindow {
  public:
    class Handler {
    public:
      virtual ~Handler() {}
      // On the prompt's thread; minutes 0 means the default
      virtual void answerPrompt(uint64_t id, bool approve, int minutes) = 0;
    };

    PromptWindow(Handler* handler, bool onInputDesktop);
    ~PromptWindow();

    // The current questions; none hides the window
    void update(int defaultMinutes,
                const std::vector<access::Prompt>& prompts);

    // The window's thread still answers (any thread)
    bool responsive();

    struct Impl;

  private:
    void threadMain(bool onInputDesktop);

    Impl* impl;
    std::thread thread;
  };

};

#endif
