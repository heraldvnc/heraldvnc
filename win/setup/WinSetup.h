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

// -=- WinSetup.h
//
// The real registry and machine for ApplyPlan.h, and the command line of
// heraldvnc-config that the installer calls (D74):
//
//   heraldvnc-config -apply [/CONFIG=file] [/Part=machine|user|both] [/Key=value ...]
//   heraldvnc-config -export [-user] [file]
//   heraldvnc-config -hash            (the password on standard input)
//   heraldvnc-config -check [...]     (what -apply checks, changing nothing)
//   heraldvnc-config -probe [/Port=n] (the service is running and listening)
//   heraldvnc-config -remove          (the firewall rule, for the uninstaller)

#ifndef __HVSETUP_WINSETUP_H__
#define __HVSETUP_WINSETUP_H__

#include <string>
#include <vector>

#include "ApplyPlan.h"

namespace hvsetup {

  class RegistryStore : public Store {
  public:
    bool get(Hive hive, const std::string& key, const std::string& name,
             Value* out) override;
    bool set(Hive hive, const std::string& key, const std::string& name,
             const Value& value) override;
    bool remove(Hive hive, const std::string& key,
                const std::string& name) override;
    bool protect(Hive hive, const std::string& key) override;
  };

  class WinEnvironment : public Environment {
  public:
    std::string hostName() override;
    std::vector<std::string> addresses() override;
    std::string now() override;
    bool randomBytes(uint8_t* out, size_t n) override;
    bool directoryExists(const std::string& path) override;
    bool directoryIsOpen(const std::string& path) override;
    bool writeFile(const std::string& path, const std::string& text) override;
    bool removeFile(const std::string& path) override;
    bool setFirewallRule(const std::string& name, const std::string& port,
                         const std::string& remote,
                         const std::string& program,
                         const std::string& profiles) override;
    bool removeFirewallRule(const std::string& name) override;
  };

  // The settings an earlier install left, as canonical values
  herald::setup::Layer readSettings(Store& store, Hive hive);

  // Whether argv[1] is one of the setup commands, and if so runs it: the
  // exit code is in *exitCode (herald::setup::ExitCode, 0 for success)
  bool runSetupCommand(int argc, char** argv, int* exitCode);

}

#endif
