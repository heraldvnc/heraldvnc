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

// -=- Setup.h
//
// What the installer and the settings tool share (D74, D76, HV-PKG-11/12):
// the settings and install options that can be given in a
// heraldvnc-config.ini or as arguments, the three security profiles, how
// the layers combine and what is refused. No registry, no files, no
// Windows: only text in and a plan out, so that it can be tested
// everywhere. The Windows side turns a Plan into changes.

#ifndef __HERALD_SETUP_H__
#define __HERALD_SETUP_H__

#include <map>
#include <string>
#include <vector>

namespace herald {
namespace setup {

  // What a failed setup reports. Apart from Inno Setup's own 1-8 (the
  // installer maps these through GetCustomSetupExitCode)
  enum ExitCode {
    Ok = 0,
    UsageError = 101,       // an argument that isn't one
    IniUnreadable = 102,    // missing, or not text
    UnknownKey = 103,
    BadValue = 104,
    PasswordProblem = 105,
    Conflict = 106,         // values that can't go together
    ServiceFailed = 107,    // later steps
    NotListening = 108,
    RecordFailed = 109,     // the password record couldn't be written
    WriteFailed = 110,      // the settings couldn't be written (rolled back)
    UnsafeFolder = 111      // the install folder could be changed by users
  };

  struct Problem {
    int code;
    // Names the key and the line, never a secret value
    std::string message;
  };

  // key (canonical spelling) -> value (canonical text: 0/1 for flags,
  // lists joined with commas)
  typedef std::map<std::string, std::string> Values;

  enum class Section { Install, Settings, Policy };

  // One layer: an ini file, the arguments, a profile
  struct Layer {
    Values install, settings, policy;
    bool empty() const
      { return install.empty() && settings.empty() && policy.empty(); }
  };

  enum class Type { Flag, Number, Text, Choice, List, Secret };

  struct KeyInfo {
    const char* name;
    Type type;
    long min, max;          // Number
    const char* choices;    // Choice and List: "a,b,c" (compared without
                            // regard to case); null for free text
    bool exportable;        // goes into an exported ini
  };

  enum class Profile { Locked, Standard, Legacy };

  // The key in a section, found whatever its case; null if there is none
  const KeyInfo* findKey(Section section, const std::string& name);
  // What the server does when the setting isn't given (from the server's own
  // definitions; a test checks it), or null if the setting has no plain
  // default (lists, hosts, text)
  const char* defaultOf(const std::string& name);

  // Every default we know, name -> canonical value
  Values defaultSettings();

  // What a setup with this profile and use ends up with when nothing else is
  // said: the defaults, the profile over them, and Unattended use over the access
  // mode. The wizard's Advanced page shows these, and only what the user
  // changes from them is added.
  Values effectiveSettings(Profile p, const std::string& use);

  // Every key of a section (to check them against the server, in tests)
  std::vector<const KeyInfo*> keys(Section section);

  // The value in canonical form; false and why if it doesn't fit
  bool canonicalValue(const KeyInfo& key, const std::string& value,
                      std::string* canonical, std::string* why);

  // ini text: UTF-8, UTF-8 with a BOM, or UTF-16 with a BOM (what
  // Notepad saves), with any line ends. Sections [Install], [Settings],
  // [Policy]; "key=value"; ; and # begin comments. Every problem found is
  // added, not only the first.
  bool parseIni(const std::string& bytes, Layer* out,
                std::vector<Problem>* problems);

  // The command line after the program name. "/Key=value" sets an install
  // option, "/S:Key=value" a setting, "/P:Key=value" a policy; a bare
  // "/Key" is a flag set to 1. The installer's own switches (/SILENT,
  // /DIR= ...) are skipped. Config is left in *config, not in the layer.
  bool parseArguments(const std::vector<std::string>& args, Layer* out,
                      std::string* config, std::vector<Problem>* problems);
  bool isInnoSwitch(const std::string& name);

  const char* profileName(Profile p);
  bool parseProfile(const std::string& name, Profile* p);

  // What a profile sets, before the answers and the layers on top
  Layer profileLayer(Profile p);

  // How a password was given
  enum class PasswordKind {
    None,           // not for this profile (Locked down: accounts only)
    Accounts,       // Windows accounts only, asked for
    Long,           // Password=: the HeraldVNC password, to be hashed
    Hash,           // PasswordHash=: already a hash
    Random,         // RandomPassword=1: made on the machine, recorded
    Classic,        // LegacyPassword=: 8 characters at most
    ClassicRandom,  // Legacy with RandomPassword=1: 8 characters
    Empty           // Legacy and AllowEmptyPassword=1
  };

  struct Inputs {
    Layer arguments, ini;
    // Settings an earlier install left, if any
    Layer existing;
    bool upgrade = false;
    // A profile applies on a fresh install, on an upgrade only if asked
    // for (/Profile= or Reconfigure=1)
    bool reconfigure = false;
  };

  struct Plan {
    Profile profile = Profile::Standard;
    bool profileApplied = false;
    // What to write: everything the profile, the answers, the ini and the
    // arguments set, later layers winning. Not what an upgrade keeps.
    Values settings;
    Values policy;
    // The install options, with the defaults filled in
    Values install;
    PasswordKind password = PasswordKind::None;
    // Password= or LegacyPassword=: only in memory, never logged
    std::string secret;
    std::string hash, readOnlyHash;
    // The addresses the firewall rule allows: "subnet", "any" or a list
    // (a list may start with "subnet," for the local network and more)
    std::string firewall;
    // The rule also covers public networks (Domain and Private otherwise)
    bool firewallPublic = false;
    std::vector<std::string> warnings;
  };

  // Combines the layers and checks everything before anything is
  // changed: false and the problems (all of them) if the setup can't go on.
  bool resolve(const Inputs& in, Plan* plan, std::vector<Problem>* problems);

  // Adds to *top what lower has and top hasn't: the wizard's answers go
  // under the ini and the arguments, which are asked about only what they
  // leave open
  void fillMissing(Layer* top, const Layer& lower);

  // An ini for another machine from these settings: only keys that mean
  // the same elsewhere, no secrets, nothing about this machine
  std::string exportIni(const Layer& settings);

  // Whether text has the shape of PasswordHash.h's hash
  bool looksLikePasswordHash(const std::string& s);

}
}

#endif
