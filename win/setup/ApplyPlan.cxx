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

#include <string.h>

#include <stdexcept>

#include <rfb/PasswordHash.h>
#include <rfb/obfuscate.h>

#include "ApplyPlan.h"

using namespace herald::setup;

namespace hvsetup {

const char* const SettingsKey = "Software\\HeraldVNC\\Server";
const char* const PolicyKey = "SOFTWARE\\Policies\\HeraldVNC\\Server";
const char* const RunKey = "Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const char* const RunValue = "HeraldVNC";
const char* const FirewallRuleName = "HeraldVNC Server";

// The classic password's value and the HeraldVNC password's
static const char* const ClassicName = "Password";
static const char* const HashName = "PasswordHash";
static const char* const ReadOnlyHashName = "ReadOnlyPasswordHash";

std::string makeRandomPassword(Environment& env, size_t length)
{
  // No 0 O 1 l I: it may be read off a printout and typed
  static const char alphabet[] =
    "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789";
  const size_t n = sizeof(alphabet) - 1;
  // Above this a byte would favour the first characters
  const unsigned limit = 256 - (256 % n);

  std::string out;
  while (out.size() < length) {
    uint8_t buf[64];
    if (!env.randomBytes(buf, sizeof(buf)))
      return "";
    for (uint8_t b : buf) {
      if (b < limit && out.size() < length)
        out += alphabet[b % n];
    }
  }
  return out;
}

static std::string csv(const std::string& f)
{
  std::string s = "\"";
  for (char c : f) {
    if (c == '"')
      s += '"';
    s += c;
  }
  return s + "\"";
}

std::string recordText(const std::string& host,
                       const std::vector<std::string>& addresses,
                       const std::string& port, const std::string& password,
                       const std::string& when)
{
  std::string addr;
  for (size_t i = 0; i < addresses.size(); i++)
    addr += (i ? ";" : "") + addresses[i];
  // A header and one line, so that the files of many machines can be put
  // end to end (without their headers) into one table
  return "host,addresses,port,password,time\r\n" + csv(host) + "," +
         csv(addr) + "," + csv(port) + "," + csv(password) + "," +
         csv(when) + "\r\n";
}

// One thing to do to the registry
struct Write {
  Hive hive;
  std::string key, name;
  bool remove;
  Value value;
  std::string what;
};

static void setValue(std::vector<Write>* w, Hive hive, const std::string& key,
                     const std::string& name, const Value& v)
{
  Write x;
  x.hive = hive; x.key = key; x.name = name; x.remove = false;
  x.value = v; x.what = name;
  w->push_back(x);
}

static void removeValue(std::vector<Write>* w, Hive hive,
                        const std::string& key, const std::string& name)
{
  Write x;
  x.hive = hive; x.key = key; x.name = name; x.remove = true;
  x.what = std::string("remove ") + name;
  w->push_back(x);
}

// A setting in the form the server reads: a number or a flag as a DWORD, the
// rest as text (what the settings tool writes too)
static Value typed(Section section, const std::string& name,
                   const std::string& value)
{
  const KeyInfo* k = findKey(section, name);
  if ((k && (k->type == Type::Flag || k->type == Type::Number)) ||
      name == "PortNumber")
    return Value::ofDword((uint32_t)strtoul(value.c_str(), nullptr, 10));
  return Value::ofString(value);
}

static std::string recordPath(const std::string& dir, const std::string& host)
{
  std::string sep = (dir.empty() || dir.back() == '\\' || dir.back() == '/')
                      ? "" : "\\";
  // The host name is ours, but a file name must not have a path in it
  std::string name;
  for (char c : host)
    name += (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.')
              ? c : '_';
  return dir + sep + name + ".csv";
}

Result apply(const Plan& plan, Store& store, Environment& env,
             const Options& opt)
{
  Result r;
  auto fail = [&](int code, const std::string& msg) {
    r.code = code;
    r.message = msg;
    return r;
  };

  const bool service = plan.install.count("Mode") == 0 ||
                       plan.install.at("Mode") != "User";
  const bool doMachine = opt.part != Part::User;
  const bool doUser = opt.part != Part::Machine;
  const Hive settingsHive = service ? Hive::Machine : Hive::User;
  // The settings go with the mode; the policy is always the machine's
  const bool doSettings = service ? doMachine : doUser;

  // 1. The password, in its stored form (before anything is changed)
  std::string generated;      // a password made here, for the record
  Value classicValue;
  bool haveClassic = false, haveHash = false;
  std::string hash, readOnlyHash = plan.readOnlyHash;
  unsigned iterations = opt.hashIterations ? opt.hashIterations
                                           : rfb::DefaultHashIterations;
  try {
    switch (plan.password) {
    case PasswordKind::Long:
      hash = rfb::makePasswordHash(plan.secret.c_str(), iterations);
      haveHash = true;
      break;
    case PasswordKind::Hash:
      hash = plan.hash;
      haveHash = true;
      break;
    case PasswordKind::Random:
      generated = makeRandomPassword(env, 20);
      if (generated.empty())
        return fail(PasswordProblem, "no random data to make a password with");
      hash = rfb::makePasswordHash(generated.c_str(), iterations);
      haveHash = true;
      break;
    case PasswordKind::Classic:
      classicValue = Value::ofBinary(rfb::obfuscate(plan.secret.c_str()));
      haveClassic = true;
      break;
    case PasswordKind::ClassicRandom:
      generated = makeRandomPassword(env, 8);
      if (generated.empty())
        return fail(PasswordProblem, "no random data to make a password with");
      classicValue = Value::ofBinary(rfb::obfuscate(generated.c_str()));
      haveClassic = true;
      break;
    default:
      break;
    }
  } catch (std::exception& e) {
    return fail(PasswordProblem, e.what());
  }

  // 2. The record of a password made here: its folder must be there
  std::string record;
  if (!generated.empty() && doMachine) {
    std::string dir = plan.install.count("PasswordDir")
                        ? plan.install.at("PasswordDir") : "";
    if (dir.empty())
      return fail(PasswordProblem,
                  "a generated password needs PasswordDir=, where it is "
                  "recorded (nobody could know it otherwise)");
    if (!env.directoryExists(dir))
      return fail(RecordFailed, "the password folder does not exist: " + dir);
    record = recordPath(dir, env.hostName());
    if (env.directoryIsOpen(dir))
      r.warnings.push_back(
        "the password folder can be read by ordinary users: restrict "
        "its permissions, and delete the files once the passwords are "
        "in your vault");
  }

  // 3. What to write
  std::vector<Write> writes;
  if (doSettings) {
    for (const auto& kv : plan.settings)
      setValue(&writes, settingsHive, SettingsKey, kv.first,
               typed(Section::Settings, kv.first, kv.second));
    if (haveHash)
      setValue(&writes, settingsHive, SettingsKey, HashName,
               Value::ofString(hash));
    if (!readOnlyHash.empty())
      setValue(&writes, settingsHive, SettingsKey, ReadOnlyHashName,
               Value::ofString(readOnlyHash));
    if (haveClassic)
      setValue(&writes, settingsHive, SettingsKey, ClassicName, classicValue);

    // A profile chosen again takes the old passwords it doesn't use away:
    // a forgotten classic password is a weak way in
    if (plan.profileApplied) {
      switch (plan.password) {
      case PasswordKind::Long:
      case PasswordKind::Hash:
      case PasswordKind::Random:
        removeValue(&writes, settingsHive, SettingsKey, ClassicName);
        break;
      case PasswordKind::Classic:
      case PasswordKind::ClassicRandom:
      case PasswordKind::Empty:
        removeValue(&writes, settingsHive, SettingsKey, HashName);
        break;
      case PasswordKind::Accounts:
      case PasswordKind::None:
        removeValue(&writes, settingsHive, SettingsKey, ClassicName);
        removeValue(&writes, settingsHive, SettingsKey, HashName);
        break;
      }
      if (readOnlyHash.empty() && plan.password != PasswordKind::Long &&
          plan.password != PasswordKind::Hash &&
          plan.password != PasswordKind::Random)
        removeValue(&writes, settingsHive, SettingsKey, ReadOnlyHashName);
    }
  }
  if (doMachine) {
    for (const auto& kv : plan.policy)
      setValue(&writes, Hive::Machine, PolicyKey, kv.first,
               typed(Section::Policy, kv.first, kv.second));
  }
  if (doUser && !service) {
    bool autostart = plan.install.count("Autostart") == 0 ||
                     plan.install.at("Autostart") != "0";
    if (autostart && !opt.serverExe.empty())
      setValue(&writes, Hive::User, RunKey, RunValue,
               Value::ofString("\"" + opt.serverExe + "\" -noconsole"));
    else if (autostart)
      r.warnings.push_back("no program to start with Windows is known");
    else
      removeValue(&writes, Hive::User, RunKey, RunValue);
  }

  // 4. What is there now, to put back
  struct Old { Write w; bool existed; Value value; };
  std::vector<Old> old;
  for (const Write& w : writes) {
    Old o;
    o.w = w;
    o.existed = store.get(w.hive, w.key, w.name, &o.value);
    old.push_back(o);
  }

  // 5. The record first: if it can't be written nothing else is changed
  if (!record.empty()) {
    std::string port = plan.install.count("Port") ? plan.install.at("Port")
                                                   : "5900";
    if (!env.writeFile(record, recordText(env.hostName(), env.addresses(),
                                          port, generated, env.now())))
      return fail(RecordFailed,
                  "the password record could not be written: " + record);
    r.recordFile = record;
    r.log.push_back("recorded the generated password in " + record);
  }

  // 6. Write, and put it all back if one write fails. The service's key is
  // closed to ordinary users before anything goes into it.
  size_t done = 0;
  bool ok = true;
  if (doSettings && settingsHive == Hive::Machine && !writes.empty() &&
      !store.protect(Hive::Machine, SettingsKey)) {
    // With a password about to go in, that is no place to put it
    if (haveHash || haveClassic || !readOnlyHash.empty()) {
      if (!record.empty()) {
        env.removeFile(record);
        r.recordFile.clear();
      }
      return fail(WriteFailed,
                  "the service's settings can't be made readable by "
                  "administrators only");
    }
    r.warnings.push_back(
      "the service's settings can't be made readable by administrators only");
  }
  for (const Write& w : writes) {
    bool good = w.remove ? store.remove(w.hive, w.key, w.name)
                         : store.set(w.hive, w.key, w.name, w.value);
    if (!good) {
      ok = false;
      r.message = "could not write " + w.name;
      break;
    }
    done++;
  }
  if (!ok) {
    for (size_t i = done + 1; i-- > 0;) {
      if (i >= old.size())
        continue;
      const Old& o = old[i];
      if (o.existed)
        store.set(o.w.hive, o.w.key, o.w.name, o.value);
      else
        store.remove(o.w.hive, o.w.key, o.w.name);
    }
    if (!record.empty()) {
      env.removeFile(record);
      r.recordFile.clear();
    }
    r.code = WriteFailed;
    r.log.push_back("a write failed: the changes were rolled back");
    return r;
  }

  // 7. The firewall: for a fresh install, or when the port or the scope was
  // given; an upgrade that says nothing about them leaves the rule alone
  if (doMachine) {
    bool asked = plan.profileApplied || plan.install.count("Port") > 0 ||
                 plan.install.count("Firewall") > 0;
    // A port given on the command line is in plan.install; otherwise the
    // one the settings had
    std::string port = plan.install.count("Port") ? plan.install.at("Port")
                                                   : "";
    if (port.empty()) {
      Value pv;
      port = (store.get(settingsHive, SettingsKey, "PortNumber", &pv) &&
              pv.kind == Value::Dword) ? std::to_string(pv.dword) : "5900";
    }
    if (asked && !plan.firewall.empty()) {
      bool good = true;
      if (plan.firewall == "none") {
        good = env.removeFirewallRule(FirewallRuleName);
        r.log.push_back("no firewall rule asked for: removed ours");
      } else {
        // "subnet" is the local network, in a list or alone
        std::string remote;
        {
          size_t at = 0;
          const std::string& f = plan.firewall;
          while (at <= f.size()) {
            size_t comma = f.find(',', at);
            if (comma == std::string::npos)
              comma = f.size();
            std::string item = f.substr(at, comma - at);
            if (item == "subnet")
              item = "LocalSubnet";
            else if (item == "any")
              item = "Any";
            remote += (remote.empty() ? "" : ",") + item;
            at = comma + 1;
          }
        }
        std::string profiles = plan.firewallPublic ? "any"
                                                   : "domain,private";
        good = env.setFirewallRule(FirewallRuleName, port, remote,
                                   opt.serverExe, profiles);
        r.log.push_back("firewall rule \"" + std::string(FirewallRuleName) +
                        "\": TCP " + port + " from " + remote + " on " +
                        (plan.firewallPublic ? "all networks"
                                             : "domain and private networks"));
      }
      if (!good) {
        for (size_t i = old.size(); i-- > 0;) {
          const Old& o = old[i];
          if (o.existed)
            store.set(o.w.hive, o.w.key, o.w.name, o.value);
          else
            store.remove(o.w.hive, o.w.key, o.w.name);
        }
        if (!record.empty()) {
          env.removeFile(record);
          r.recordFile.clear();
        }
        r.log.push_back("the firewall rule failed: the changes were "
                        "rolled back");
        return fail(ServiceFailed, "the firewall rule could not be set");
      }
    }
  }

  for (const Write& w : writes)
    r.log.push_back(std::string(w.hive == Hive::Machine ? "HKLM " : "HKCU ") +
                    w.key + ": " + w.what);
  return r;
}

}
