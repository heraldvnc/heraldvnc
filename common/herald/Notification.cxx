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

// -=- Notification.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <herald/Notification.h>

using namespace herald;

std::string herald::displayName(const Session& s)
{
  if (s.name.empty())
    return "Unknown Remote User";
  return s.name;
}

static void addList(std::vector<TextRun>& runs,
                    const std::vector<const Session*>& list, size_t max)
{
  size_t shown = (max && list.size() > max) ? max : list.size();
  for (size_t i = 0; i < shown; i++) {
    if (i > 0)
      runs.push_back({", ", false});
    runs.push_back({displayName(*list[i]), list[i]->name.empty()});
    runs.push_back({" at " + list[i]->address, false});
  }
  if (shown < list.size())
    runs.push_back({", and " + std::to_string(list.size() - shown) +
                    " more", true});
}

std::vector<TextRun> herald::notificationText(
  const std::vector<Session>& sessions, size_t maxListed)
{
  std::vector<const Session*> controlled, viewed;
  std::vector<TextRun> runs;

  for (const Session& s : sessions)
    (s.control ? controlled : viewed).push_back(&s);

  if (!controlled.empty()) {
    runs.push_back({"This computer is being remotely controlled by: ",
                    false});
    addList(runs, controlled, maxListed);
  }
  if (!viewed.empty()) {
    if (controlled.empty())
      runs.push_back({"This computer is being remotely viewed by: ", false});
    else
      runs.push_back({". Viewed by: ", false});
    addList(runs, viewed, maxListed);
  }

  return runs;
}

std::string herald::plainText(const std::vector<TextRun>& runs)
{
  std::string s;
  for (const TextRun& r : runs)
    s += r.text;
  return s;
}

bool herald::hasNewSession(const std::vector<Session>& before,
                           const std::vector<Session>& after)
{
  for (const Session& a : after) {
    bool known = false;
    for (const Session& b : before) {
      if (b.id == a.id) {
        known = true;
        break;
      }
    }
    if (!known)
      return true;
  }
  return false;
}
