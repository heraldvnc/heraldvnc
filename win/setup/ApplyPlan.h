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

// -=- ApplyPlan.h
//
// Turns a herald::setup::Plan into the settings of an installed HeraldVNC
// (D74, D76): the server's registry values, the policy values, the
// password in its stored form, and the record of a generated password. The
// registry and the machine are behind two small interfaces, so that it is
// tested without touching either.
//
// Nothing is changed until everything has been checked; if a write fails
// the values already written are put back, and a password record made for
// this run is removed.

#ifndef __HVSETUP_APPLYPLAN_H__
#define __HVSETUP_APPLYPLAN_H__

#include <stdint.h>

#include <string>
#include <vector>

#include <herald/Setup.h>

namespace hvsetup {

  enum class Hive { Machine, User };   // HKLM, HKCU

  struct Value {
    enum Kind { String, Dword, Binary } kind = String;
    std::string str;
    uint32_t dword = 0;
    std::vector<uint8_t> bin;

    static Value ofString(const std::string& s)
      { Value v; v.kind = String; v.str = s; return v; }
    static Value ofDword(uint32_t d)
      { Value v; v.kind = Dword; v.dword = d; return v; }
    static Value ofBinary(const std::vector<uint8_t>& b)
      { Value v; v.kind = Binary; v.bin = b; return v; }
    bool operator==(const Value& o) const
      { return kind == o.kind && str == o.str && dword == o.dword &&
               bin == o.bin; }
  };

  // The registry, as the setup sees it
  class Store {
  public:
    virtual ~Store() {}
    // False if there is no such value
    virtual bool get(Hive hive, const std::string& key,
                     const std::string& name, Value* out) = 0;
    virtual bool set(Hive hive, const std::string& key,
                     const std::string& name, const Value& value) = 0;
    // Removing what isn't there counts as success
    virtual bool remove(Hive hive, const std::string& key,
                        const std::string& name) = 0;
    // Before secrets are written to a key: make it readable by
    // administrators and the system only (it holds the password)
    virtual bool protect(Hive /*hive*/, const std::string& /*key*/)
      { return true; }
  };

  // The machine, as the setup sees it
  class Environment {
  public:
    virtual ~Environment() {}
    virtual std::string hostName() = 0;
    // Every address but the loopback ones
    virtual std::vector<std::string> addresses() = 0;
    // Local time, "2026-11-17 14:03:00"
    virtual std::string now() = 0;
    // From the system's cryptographic generator
    virtual bool randomBytes(uint8_t* out, size_t n) = 0;
    virtual bool directoryExists(const std::string& path) = 0;
    // Whether ordinary users can read it (Everyone, Users, Authenticated
    // Users): where passwords are kept, that is a warning
    virtual bool directoryIsOpen(const std::string& path) = 0;
    // Written whole or not at all
    virtual bool writeFile(const std::string& path,
                           const std::string& text) = 0;
    virtual bool removeFile(const std::string& path) = 0;
    // Windows Firewall: an inbound rule for the TCP port, from remote (\"Any\",
    // \"LocalSubnet\" or a list of addresses), replacing any of that name; profiles is "any" or
    // a list of "domain", "private", "public"
    virtual bool setFirewallRule(const std::string& name,
                                 const std::string& port,
                                 const std::string& remote,
                                 const std::string& program,
                                 const std::string& profiles) = 0;
    virtual bool removeFirewallRule(const std::string& name) = 0;
  };

  enum class Part {
    Machine,    // HKLM: the service's settings, the policy, the record
    User,       // HKCU: the settings of user mode and its autostart
    Both
  };

  struct Options {
    Part part = Part::Both;
    // For user mode's autostart
    std::string serverExe;
    // Fewer rounds in tests
    unsigned hashIterations = 0;
  };

  struct Result {
    int code = herald::setup::Ok;
    std::string message;
    // What was done and what wasn't: never a password
    std::vector<std::string> log;
    std::vector<std::string> warnings;
    // The password record's file, if one was made
    std::string recordFile;
  };

  // The registry places (as the server reads them)
  extern const char* const SettingsKey;     // Software\HeraldVNC\Server
  extern const char* const PolicyKey;       // SOFTWARE\Policies\HeraldVNC\Server
  extern const char* const RunKey;          // ...\Windows\CurrentVersion\Run
  extern const char* const RunValue;        // HeraldVNC
  extern const char* const FirewallRuleName;  // HeraldVNC Server

  // A password of this many characters from an alphabet without look-alikes
  // (0 O 1 l I), made with env's generator; empty if it has none
  std::string makeRandomPassword(Environment& env, size_t length);

  // One line of the record: host name, addresses, port, password, time
  std::string recordText(const std::string& host,
                         const std::vector<std::string>& addresses,
                         const std::string& port,
                         const std::string& password,
                         const std::string& when);

  Result apply(const herald::setup::Plan& plan, Store& store,
               Environment& env, const Options& options);

}

#endif
