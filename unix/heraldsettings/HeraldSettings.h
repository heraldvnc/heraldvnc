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

// -=- HeraldSettings.h
//
// The Linux servers' settings files (HV-PKG-10, D119): the user's
// ~/.config/heraldvnc/server and the administrator's /etc/heraldvnc/server,
// one "Name=value" per line with the command line's parameter names, "#"
// starts a comment. The administrator's file wins over the user's file and
// the command line, like the Windows policy key: its values are set first
// and can't be changed after. The command line wins over the user's file.

#ifndef __UNIX_HERALD_SETTINGS_H__
#define __UNIX_HERALD_SETTINGS_H__

#include <set>
#include <string>
#include <vector>

namespace herald {
namespace settings {

  struct Problem {
    std::string where;  // "file:line"
    std::string text;
    bool fatal;         // the server must not start with it
  };

  // Applies the "Name=value" lines of text to the global configuration.
  // With enforce, each value is locked and its name added to enforced. A
  // name in enforced already is skipped (with a warning) when enforce is
  // false. An unknown name is a warning (a newer server's setting); a
  // value that the setting refuses is fatal. Returns false if any problem
  // is fatal.
  bool apply(const std::string& text, const char* source, bool enforce,
             std::set<std::string>* enforced,
             std::vector<Problem>* problems);

  // Reads both files and applies them, logging what was enforced and every
  // problem. A file that someone other than its owner (or root) could
  // change is refused. Returns false when the server must exit (status 1).
  bool load();
  // One of them: the administrator's (system) or the user's
  bool loadFile(const std::string& path, bool system);

  // Call with each command-line argument before the configuration handles
  // it: warns when it names a setting the administrator's file enforces.
  void checkArg(const char* arg);

  // Whether some way to log in is set up (D118): a HeraldVNC password, a
  // classic password or password file, users for the Plain logins, or a
  // security type without a password chosen on purpose. When not, the
  // server logs what to set and exits quietly, opening no port.
  bool configured();
  void logNotConfigured(const char* program);

  // The files, for messages and the manual pages
  const char* systemFile();
  std::string userFile();

}
}

#endif
