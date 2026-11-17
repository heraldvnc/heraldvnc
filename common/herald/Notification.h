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

// -=- Notification.h
//
// What the connection notifications say (HV-NOT-1, HV-NOT-2, D35):
// "This computer is being remotely controlled by: alice at 192.0.2.1,
// Unknown Remote User at 198.51.100.7", with "viewed" for view-only
// connections. Kept apart from the windows that show it, so it can be
// tested.

#ifndef __HERALD_NOTIFICATION_H__
#define __HERALD_NOTIFICATION_H__

#include <stdint.h>

#include <string>
#include <vector>

namespace herald {

  // One remote user who is connected (authenticated)
  struct Session {
    uint64_t id;
    std::string name;       // empty if unknown
    std::string address;    // the remote user's own address
    bool control;           // false while view-only

    bool operator==(const Session& o) const {
      return id == o.id && name == o.name && address == o.address &&
             control == o.control;
    }
    bool operator!=(const Session& o) const { return !(*this == o); }
  };

  // A piece of text; alert pieces are shown in red
  struct TextRun {
    std::string text;
    bool alert;
  };

  // The name to show: the user name, or "Unknown Remote User"
  std::string displayName(const Session& s);

  // The whole notification, e.g. for the toast and the banner. Empty if
  // nobody is connected.
  // maxListed (if not 0): at most that many are named in each list, then
  // "and N more": a crowd doesn't fill the screen, but the count is said
  std::vector<TextRun> notificationText(const std::vector<Session>& sessions,
                                        size_t maxListed = 0);

  // The same as plain text
  std::string plainText(const std::vector<TextRun>& runs);

  // True if "after" has a session that "before" didn't: someone new
  // connected, which is when the toast appears
  bool hasNewSession(const std::vector<Session>& before,
                     const std::vector<Session>& after);

};

#endif
