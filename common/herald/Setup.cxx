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

#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <set>

#include <herald/Setup.h>

namespace herald {
namespace setup {

// ---- text helpers -------------------------------------------------------

static std::string lower(std::string s)
{
  for (char& c : s)
    c = (char)tolower((unsigned char)c);
  return s;
}

static std::string trim(const std::string& s)
{
  size_t a = 0, b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t'))
    a++;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'))
    b--;
  return s.substr(a, b - a);
}

static std::vector<std::string> split(const std::string& s, const char* seps)
{
  std::vector<std::string> out;
  std::string cur;
  for (char c : s) {
    if (strchr(seps, c)) {
      out.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  out.push_back(cur);
  return out;
}

static std::string join(const std::vector<std::string>& v, const char* sep)
{
  std::string s;
  for (size_t i = 0; i < v.size(); i++)
    s += (i ? sep : "") + v[i];
  return s;
}

// ---- the keys -----------------------------------------------------------

static const char* const AccessModes =
  "Unattended,NotifyOnly,AllowUnlessRefused,RequireViewOnly,RequireReject";
static const char* const SecTypes =
  "None,VncAuth,Plain,TLSNone,TLSVnc,TLSPlain,X509None,X509Vnc,X509Plain,"
  "RA2,RA2_256";

#define FLAG(n, e)    { n, Type::Flag, 0, 1, nullptr, e }
#define NUM(n, lo, hi) { n, Type::Number, lo, hi, nullptr, true }
#define CHOICE(n, c)  { n, Type::Choice, 0, 0, c, true }
#define LIST(n, c)    { n, Type::List, 0, 0, c, true }
#define TEXT(n, e)    { n, Type::Text, 0, 0, nullptr, e }
#define SECRET(n)     { n, Type::Secret, 0, 0, nullptr, false }

// What the installer asks, and how a password comes in (D74, D76)
static const KeyInfo installKeys[] = {
  CHOICE("Profile", "Locked,Standard,Legacy"),
  CHOICE("Use", "Attended,Unattended,Both"),
  CHOICE("Who", "Network,Guacamole,Both"),
  LIST("Gateway", nullptr),
  NUM("Port", 1, 65535),
  TEXT("Firewall", true),
  FLAG("PublicNetworks", false),
  CHOICE("Mode", "Service,User"),
  FLAG("Autostart", true),
  TEXT("AllowedGroup", true),
  FLAG("Reconfigure", false),
  SECRET("Password"),
  SECRET("PasswordHash"),
  SECRET("ReadOnlyPasswordHash"),
  SECRET("LegacyPassword"),
  FLAG("RandomPassword", false),
  FLAG("AccountsOnly", false),
  FLAG("AllowEmptyPassword", false),
  TEXT("PasswordDir", false),
};

// The server's settings, as the registry names them
static const KeyInfo settingsKeys[] = {
  TEXT("Hosts", true),
  LIST("TrustedGateways", nullptr),
  LIST("SecurityTypes", SecTypes),
  LIST("RA2Login", "Account,VncPassword"),
  FLAG("RequireUsername", true),
  LIST("PlainUsers", nullptr),
  FLAG("RequireNamedUsers", true),
  CHOICE("AccessMode", AccessModes),
  NUM("AllowSeconds", 3, 60),
  NUM("PromptSeconds", 10, 120),
  NUM("ApprovalMinutes", 1, 1440),
  NUM("CooldownSeconds", 3, 600),
  FLAG("AllowRaiseMode", true),
  FLAG("RemoteSecureDesktop", true),
  FLAG("ShowBanner", true),
  CHOICE("BannerSize", "Small,Medium,Large"),
  FLAG("BannerReserveSpace", true),
  NUM("NotificationSeconds", 3, 10),
  FLAG("AcceptKeyEvents", true),
  FLAG("AcceptPointerEvents", true),
  FLAG("AcceptCutText", true),
  FLAG("SendCutText", true),
  FLAG("DisableLocalInputs", true),
  FLAG("RemoveWallpaper", true),
  FLAG("AlwaysShared", true),
  FLAG("NeverShared", true),
  NUM("IdleTimeout", 0, INT_MAX),
  NUM("MaxConnectionTime", 0, INT_MAX),
  NUM("MaxDisconnectionTime", 0, INT_MAX),
  // This machine's own: not exported
  TEXT("Log", false),
};

// Only what the server reads from the policy key
static const char* const policyNames[] = {
  "AccessMode", "AllowSeconds", "PromptSeconds", "ApprovalMinutes",
  "CooldownSeconds", "RequireNamedUsers", "AllowRaiseMode",
  "RemoteSecureDesktop", "ShowBanner",
};

static const KeyInfo* find(const KeyInfo* table, size_t n,
                           const std::string& name)
{
  std::string l = lower(name);
  for (size_t i = 0; i < n; i++) {
    if (lower(table[i].name) == l)
      return &table[i];
  }
  return nullptr;
}

const KeyInfo* findKey(Section section, const std::string& name)
{
  switch (section) {
  case Section::Install:
    return find(installKeys, sizeof(installKeys) / sizeof(installKeys[0]),
                name);
  case Section::Settings:
    return find(settingsKeys, sizeof(settingsKeys) / sizeof(settingsKeys[0]),
                name);
  case Section::Policy:
    for (const char* p : policyNames) {
      if (lower(p) == lower(name))
        return findKey(Section::Settings, name);
    }
    return nullptr;
  }
  return nullptr;
}

std::vector<const KeyInfo*> keys(Section section)
{
  std::vector<const KeyInfo*> out;
  switch (section) {
  case Section::Install:
    for (const KeyInfo& k : installKeys)
      out.push_back(&k);
    break;
  case Section::Settings:
    for (const KeyInfo& k : settingsKeys)
      out.push_back(&k);
    break;
  case Section::Policy:
    for (const char* p : policyNames)
      out.push_back(findKey(Section::Settings, p));
    break;
  }
  return out;
}

static const char* const MaxText = "too long";

bool canonicalValue(const KeyInfo& key, const std::string& raw,
                    std::string* canonical, std::string* why)
{
  std::string v = key.type == Type::Secret ? raw : trim(raw);
  if (!v.empty() && v.back() == '\r')
    v.pop_back();

  for (char c : v) {
    if ((unsigned char)c < 0x20 && c != '\t') {
      *why = "contains a control character";
      return false;
    }
  }
  if (v.size() > 1024) {
    *why = MaxText;
    return false;
  }

  switch (key.type) {
  case Type::Flag: {
    std::string l = lower(v);
    if (l == "1" || l == "true" || l == "yes" || l == "on")
      *canonical = "1";
    else if (l == "0" || l == "false" || l == "no" || l == "off")
      *canonical = "0";
    else {
      *why = "must be 0 or 1";
      return false;
    }
    return true;
  }
  case Type::Number: {
    if (v.empty() || v.find_first_not_of("0123456789") != std::string::npos ||
        v.size() > 10) {
      *why = "must be a whole number";
      return false;
    }
    long n = strtol(v.c_str(), nullptr, 10);
    if (n < key.min || n > key.max) {
      *why = "must be from " + std::to_string(key.min) + " to " +
             (key.max == INT_MAX ? std::string("2147483647")
                                 : std::to_string(key.max));
      return false;
    }
    *canonical = std::to_string(n);
    return true;
  }
  case Type::Choice: {
    for (const std::string& c : split(key.choices, ",")) {
      if (lower(c) == lower(v)) {
        *canonical = c;
        return true;
      }
    }
    *why = std::string("must be one of ") + join(split(key.choices, ","), ", ");
    return false;
  }
  case Type::List: {
    std::vector<std::string> out;
    for (const std::string& item : split(v, ",;")) {
      std::string t = trim(item);
      if (t.empty())
        continue;
      if (key.choices) {
        bool found = false;
        for (const std::string& c : split(key.choices, ",")) {
          if (lower(c) == lower(t)) {
            t = c;
            found = true;
            break;
          }
        }
        if (!found) {
          *why = "\"" + t + "\" is not one of " +
                 join(split(key.choices, ","), ", ");
          return false;
        }
      }
      out.push_back(t);
    }
    if (key.choices && out.empty()) {
      *why = "must not be empty";
      return false;
    }
    *canonical = join(out, ",");
    return true;
  }
  case Type::Text:
  case Type::Secret:
    *canonical = v;
    return true;
  }
  return false;
}

// ---- ini text -----------------------------------------------------------

// To UTF-8. Notepad's "Unicode" is UTF-16 with a byte order mark.
static bool toUtf8(const std::string& in, std::string* out)
{
  const unsigned char* d = (const unsigned char*)in.data();
  size_t n = in.size();
  if (n >= 3 && d[0] == 0xEF && d[1] == 0xBB && d[2] == 0xBF) {
    *out = in.substr(3);
    return true;
  }
  bool le = n >= 2 && d[0] == 0xFF && d[1] == 0xFE;
  bool be = n >= 2 && d[0] == 0xFE && d[1] == 0xFF;
  // UTF-16 without a mark: ASCII text has a zero in every other byte
  if (!le && !be && n >= 4 && n % 2 == 0) {
    bool zeroOdd = true, zeroEven = true;
    for (size_t i = 0; i + 1 < n && (zeroOdd || zeroEven); i += 2) {
      if (d[i + 1] != 0) zeroOdd = false;
      if (d[i] != 0) zeroEven = false;
    }
    if (zeroOdd) le = true;
    else if (zeroEven) be = true;
    if (le || be) {
      // no mark to skip
      std::string tmp;
      for (size_t i = 0; i + 1 < n; i += 2) {
        unsigned c = le ? (d[i] | (d[i + 1] << 8)) : ((d[i] << 8) | d[i + 1]);
        if (c < 0x80) tmp += (char)c;
        else if (c < 0x800) { tmp += (char)(0xC0 | (c >> 6)); tmp += (char)(0x80 | (c & 63)); }
        else { tmp += (char)(0xE0 | (c >> 12)); tmp += (char)(0x80 | ((c >> 6) & 63)); tmp += (char)(0x80 | (c & 63)); }
      }
      *out = tmp;
      return true;
    }
  }
  if (le || be) {
    std::string tmp;
    for (size_t i = 2; i + 1 < n; i += 2) {
      unsigned c = le ? (d[i] | (d[i + 1] << 8)) : ((d[i] << 8) | d[i + 1]);
      if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) {
        unsigned c2 = le ? (d[i + 2] | (d[i + 3] << 8))
                         : ((d[i + 2] << 8) | d[i + 3]);
        if (c2 >= 0xDC00 && c2 < 0xE000) {
          unsigned cp = 0x10000 + ((c - 0xD800) << 10) + (c2 - 0xDC00);
          tmp += (char)(0xF0 | (cp >> 18));
          tmp += (char)(0x80 | ((cp >> 12) & 63));
          tmp += (char)(0x80 | ((cp >> 6) & 63));
          tmp += (char)(0x80 | (cp & 63));
          i += 2;
          continue;
        }
      }
      if (c < 0x80) tmp += (char)c;
      else if (c < 0x800) { tmp += (char)(0xC0 | (c >> 6)); tmp += (char)(0x80 | (c & 63)); }
      else { tmp += (char)(0xE0 | (c >> 12)); tmp += (char)(0x80 | ((c >> 6) & 63)); tmp += (char)(0x80 | (c & 63)); }
    }
    *out = tmp;
    return true;
  }
  // Plain bytes: a NUL means it isn't text
  if (in.find('\0') != std::string::npos)
    return false;
  *out = in;
  return true;
}

static const char* sectionName(Section s)
{
  switch (s) {
  case Section::Install: return "Install";
  case Section::Settings: return "Settings";
  case Section::Policy: return "Policy";
  }
  return "";
}

static Values& valuesOf(Layer* l, Section s)
{
  switch (s) {
  case Section::Install: return l->install;
  case Section::Settings: return l->settings;
  default: return l->policy;
  }
}

static void problem(std::vector<Problem>* v, int code, const std::string& msg)
{
  Problem p;
  p.code = code;
  p.message = msg;
  v->push_back(p);
}

// Adds one setting to a layer, saying what is wrong with it
static bool addValue(Layer* out, Section section, const std::string& name,
                     const std::string& value, const std::string& where,
                     std::vector<Problem>* problems)
{
  const KeyInfo* k = findKey(section, name);
  if (!k) {
    problem(problems, UnknownKey,
            where + "unknown " + (section == Section::Install ? "option" :
            "setting") + " \"" + name + "\" in [" + sectionName(section) + "]");
    return false;
  }
  std::string canon, why;
  if (!canonicalValue(*k, value, &canon, &why)) {
    problem(problems, BadValue, where + k->name + ": " +
            (k->type == Type::Secret ? std::string("") : "\"" + value + "\" ") +
            why);
    return false;
  }
  Values& vals = valuesOf(out, section);
  if (vals.count(k->name)) {
    problem(problems, BadValue, where + k->name + " is given twice");
    return false;
  }
  vals[k->name] = canon;
  return true;
}

bool parseIni(const std::string& bytes, Layer* out,
              std::vector<Problem>* problems)
{
  std::string text;
  if (!toUtf8(bytes, &text)) {
    problem(problems, IniUnreadable, "the ini file is not text");
    return false;
  }

  bool ok = true, haveSection = false;
  Section section = Section::Install;
  int lineNo = 0;
  for (const std::string& raw : split(text, "\n")) {
    lineNo++;
    std::string line = trim(raw);
    std::string where = "ini line " + std::to_string(lineNo) + ": ";
    if (line.empty() || line[0] == ';' || line[0] == '#')
      continue;
    if (line[0] == '[') {
      size_t e = line.find(']');
      std::string name = e == std::string::npos ? "" : lower(line.substr(1, e - 1));
      if (name == "install") section = Section::Install;
      else if (name == "settings") section = Section::Settings;
      else if (name == "policy") section = Section::Policy;
      else {
        problem(problems, UnknownKey, where + "unknown section " + line);
        ok = false;
        haveSection = false;
        continue;
      }
      haveSection = true;
      continue;
    }
    size_t eq = line.find('=');
    if (eq == std::string::npos) {
      problem(problems, IniUnreadable, where + "not \"key=value\"");
      ok = false;
      continue;
    }
    if (!haveSection) {
      problem(problems, IniUnreadable, where + "a setting outside a section");
      ok = false;
      continue;
    }
    // The value as written, apart from the ends: a Secret keeps its spaces
    std::string key = trim(line.substr(0, eq));
    std::string value = raw.substr(raw.find('=') + 1);
    if (!addValue(out, section, key, value, where, problems))
      ok = false;
  }
  return ok;
}

// ---- arguments ----------------------------------------------------------

static const char* const innoSwitches[] = {
  "silent", "verysilent", "suppressmsgboxes", "norestart", "nocancel",
  "noicons", "sp-", "dir", "group", "type", "components", "tasks",
  "mergetasks", "log", "logclose", "lang", "loadinf", "saveinf",
  "allusers", "currentuser", "closeapplications", "nocloseapplications",
  "forcecloseapplications", "noforcecloseapplications",
  "restartapplications", "norestartapplications", "restartexitcode",
  "nogui", "debug"
};

bool isInnoSwitch(const std::string& name)
{
  std::string l = lower(name);
  for (const char* s : innoSwitches) {
    if (l == s)
      return true;
  }
  // Setup's own: /SL5="..." (its loader's data), the windows it talks to
  if (l.compare(0, 2, "sl") == 0 && l.size() > 2 &&
      l.find_first_not_of("0123456789", 2) == std::string::npos)
    return true;
  // Setup starts itself again when it asks for administrator rights (a
  // double click) and passes the windows to talk to, whatever it calls
  // them: /SPAWNWND, /NOTIFYWND, /INITPROCWND, /FIRSTWND, ...
  if (l.size() > 3 && l.compare(l.size() - 3, 3, "wnd") == 0)
    return true;
  if (l == "secondphase")
    return true;
  return l == "nocloseapplications" || l == "help" || l == "?";
}

bool parseArguments(const std::vector<std::string>& args, Layer* out,
                    std::string* config, std::vector<Problem>* problems)
{
  bool ok = true;
  for (const std::string& a : args) {
    if (a.empty() || a[0] != '/') {
      problem(problems, UsageError, "unexpected argument \"" + a + "\"");
      ok = false;
      continue;
    }
    std::string name = a.substr(1), value;
    bool hasValue = false;
    size_t eq = name.find('=');
    if (eq != std::string::npos) {
      value = name.substr(eq + 1);
      name = name.substr(0, eq);
      hasValue = true;
    }
    std::string l = lower(name);
    if (isInnoSwitch(name))
      continue;
    if (l == "config") {
      *config = value;
      continue;
    }

    Section section = Section::Install;
    if (l.compare(0, 2, "s:") == 0) {
      section = Section::Settings;
      name = name.substr(2);
    } else if (l.compare(0, 2, "p:") == 0) {
      section = Section::Policy;
      name = name.substr(2);
    }
    const KeyInfo* k = findKey(section, name);
    if (!k) {
      problem(problems, UnknownKey, "unknown argument /" + name);
      ok = false;
      continue;
    }
    if (!hasValue) {
      if (k->type != Type::Flag) {
        problem(problems, BadValue, "/" + name + " needs a value (/" + name + "=...)");
        ok = false;
        continue;
      }
      value = "1";
    }
    if (!addValue(out, section, name, value, "argument /" + name + ": ",
                  problems))
      ok = false;
  }
  return ok;
}

// ---- profiles -----------------------------------------------------------

static const struct { const char* name; const char* value; } defaults[] = {
  {"AllowSeconds", "10"}, {"PromptSeconds", "30"}, {"ApprovalMinutes", "60"},
  {"CooldownSeconds", "10"}, {"RequireNamedUsers", "0"},
  {"AllowRaiseMode", "1"}, {"RemoteSecureDesktop", "1"},
  {"ShowBanner", "1"}, {"BannerSize", "Medium"},
  {"BannerReserveSpace", "0"}, {"NotificationSeconds", "5"},
  {"AcceptKeyEvents", "1"}, {"AcceptPointerEvents", "1"},
  {"AcceptCutText", "1"}, {"SendCutText", "1"},
  {"DisableLocalInputs", "0"}, {"RemoveWallpaper", "0"},
  {"AlwaysShared", "0"}, {"NeverShared", "0"},
  {"IdleTimeout", "0"}, {"MaxConnectionTime", "0"},
  // the access mode before a profile says otherwise
  {"AccessMode", "AllowUnlessRefused"},
};

const char* defaultOf(const std::string& name)
{
  std::string l = lower(name);
  for (const auto& d : defaults)
    if (lower(d.name) == l)
      return d.value;
  return nullptr;
}

Values defaultSettings()
{
  Values v;
  for (const auto& d : defaults)
    v[d.name] = d.value;
  return v;
}

const char* profileName(Profile p)
{
  switch (p) {
  case Profile::Locked: return "Locked";
  case Profile::Standard: return "Standard";
  case Profile::Legacy: return "Legacy";
  }
  return "";
}

bool parseProfile(const std::string& name, Profile* p)
{
  std::string l = lower(name);
  if (l == "locked" || l == "lockeddown") *p = Profile::Locked;
  else if (l == "standard") *p = Profile::Standard;
  else if (l == "legacy") *p = Profile::Legacy;
  else return false;
  return true;
}

Layer profileLayer(Profile p)
{
  Layer l;
  Values& s = l.settings;
  s["ShowBanner"] = "1";
  s["ApprovalMinutes"] = "60";
  switch (p) {
  case Profile::Locked:
    // Windows accounts only: nobody shares a password, and every name is
    // verified. Nobody to ask means nobody gets in (D36), so Unattended
    // doesn't go with it.
    s["AccessMode"] = "RequireReject";
    s["RequireNamedUsers"] = "1";
    s["SecurityTypes"] = "RA2_256";
    s["RA2Login"] = "Account";
    s["RequireUsername"] = "1";
    break;
  case Profile::Standard:
    s["AccessMode"] = "AllowUnlessRefused";
    s["AllowSeconds"] = "10";
    s["RequireNamedUsers"] = "0";
    s["SecurityTypes"] = "RA2_256,RA2";
    s["RA2Login"] = "Account,VncPassword";
    s["RequireUsername"] = "0";
    break;
  case Profile::Legacy:
    // The traditional VNC experience: a classic password and no
    // encryption. Said so wherever it is chosen.
    s["AccessMode"] = "NotifyOnly";
    s["RequireNamedUsers"] = "0";
    s["SecurityTypes"] = "VncAuth";
    break;
  }
  return l;
}

Values effectiveSettings(Profile p, const std::string& use)
{
  Values v = defaultSettings();
  for (const auto& kv : profileLayer(p).settings)
    v[kv.first] = kv.second;
  if (lower(use) == "unattended")
    v["AccessMode"] = "Unattended";
  return v;
}

// ---- password shape -----------------------------------------------------

bool looksLikePasswordHash(const std::string& s)
{
  std::vector<std::string> p = split(s, "$");
  if (p.size() != 4 || p[0] != "pbkdf2-sha256")
    return false;
  if (p[1].empty() || p[1].size() > 9 ||
      p[1].find_first_not_of("0123456789") != std::string::npos ||
      strtoul(p[1].c_str(), nullptr, 10) == 0)
    return false;
  auto hex = [](const std::string& h, size_t len) {
    return h.size() == len &&
           h.find_first_not_of("0123456789abcdef") == std::string::npos;
  };
  return hex(p[2], 32) && hex(p[3], 64);
}

// ---- resolving ----------------------------------------------------------

static bool isRequireMode(const std::string& m)
{
  return m == "RequireViewOnly" || m == "RequireReject";
}

// Addresses and ranges: 10.0.0.5, 10.0.0.0/24, [2001:db8::1], names aren't
static bool addressList(const std::string& s)
{
  if (s.empty())
    return false;
  for (const std::string& item : split(s, ",")) {
    if (item.empty() ||
        item.find_first_not_of("0123456789abcdefABCDEF:./[]") !=
          std::string::npos)
      return false;
  }
  return true;
}

static bool isSet(const Values& v, const char* k)
{
  auto it = v.find(k);
  return it != v.end() && !it->second.empty();
}

static bool isOn(const Values& v, const char* k)
{
  auto it = v.find(k);
  return it != v.end() && it->second == "1";
}

static void overlay(Values* base, const Values& top)
{
  for (const auto& kv : top)
    (*base)[kv.first] = kv.second;
}

bool resolve(const Inputs& in, Plan* plan, std::vector<Problem>* problems)
{
  size_t before = problems->size();
  Plan p;

  // The install options: the ini, then the arguments
  Values install;
  overlay(&install, in.ini.install);
  overlay(&install, in.arguments.install);

  // The profile
  bool profileGiven = install.count("Profile") > 0;
  p.profile = Profile::Standard;
  if (profileGiven)
    parseProfile(install["Profile"], &p.profile);
  p.profileApplied = !in.upgrade || profileGiven || isOn(install, "Reconfigure");

  if (p.profileApplied)
    overlay(&p.settings, profileLayer(p.profile).settings);

  // The answers act on a fresh install, or when asked for
  std::string use = install.count("Use") ? install["Use"] : "Both";
  // Who is left out: a gateway means both it and the local network, no
  // gateway means the local network (D81)
  std::string who = install.count("Who") ? lower(install["Who"]) : "";
  if (who.empty())
    who = install.count("Gateway") ? "both" : "network";
  bool answers = p.profileApplied || install.count("Use") ||
                 install.count("Who") || install.count("Gateway");

  if (answers && use == "Unattended")
    p.settings["AccessMode"] = "Unattended";

  // Who may log in with an account
  if (answers && install.count("AllowedGroup") && p.profile != Profile::Legacy) {
    std::string g = install["AllowedGroup"];
    if (lower(g) == "administrators")
      p.settings["PlainUsers"] = "@S-1-5-32-544";
    else if (!g.empty() && lower(g) != "heraldvnc") {
      if (g.find_first_of(",;@\\") != std::string::npos)
        problem(problems, BadValue,
                "AllowedGroup must be a group name, \"administrators\" or \"HeraldVNC\"");
      else
        p.settings["PlainUsers"] = "@S-1-5-32-544,@" + g;
    }
  }

  // The firewall: the answers, then the option itself. The local network
  // always can; a gateway's addresses are added to the rule, or are all it
  // lets in (Who=Guacamole)
  p.firewall = "subnet";
  p.firewallPublic = isOn(install, "PublicNetworks");
  if (answers && (who == "guacamole" || who == "both")) {
    std::string gw = install.count("Gateway") ? install["Gateway"] : "";
    if (!addressList(gw)) {
      problem(problems, Conflict,
              "Who=" + install["Who"] + " needs Gateway= with the gateway's "
              "address (or addresses)");
    } else {
      // Only a gateway alone is also held to its addresses by the server;
      // with the local network too the firewall alone restricts, so a PC
      // that changes network keeps working
      if (who == "guacamole") {
        std::vector<std::string> hosts;
        for (const std::string& a : split(gw, ","))
          hosts.push_back("+" + a);
        hosts.push_back("-");
        p.settings["Hosts"] = join(hosts, ",");
      }
      p.settings["TrustedGateways"] = gw;
      std::string t = p.settings["SecurityTypes"];
      if (!t.empty()) {
        t += p.profile == Profile::Legacy ? ",TLSVnc" : ",TLSPlain";
        p.settings["SecurityTypes"] = t;
      }
      p.firewall = who == "both" ? "subnet," + gw : gw;
    }
  } else if (install.count("Gateway")) {
    p.warnings.push_back("Gateway is ignored with Who=Network");
  }
  if (install.count("Firewall")) {
    std::string f = install["Firewall"];
    std::string l = lower(f);
    if (l == "subnet" || l == "any" || l == "none")
      p.firewall = l;
    else if (addressList(f))
      p.firewall = f;
    else
      problem(problems, BadValue,
              "Firewall must be subnet, any, none or a list of addresses");
  }
  if (p.profile == Profile::Locked && p.profileApplied &&
      !install.count("Firewall") && who != "guacamole")
    p.warnings.push_back(
      "Locked down is meant for listed addresses: set Firewall= "
      "(the rule now allows the local subnet)");

  // The port
  if (install.count("Port"))
    p.settings["PortNumber"] = install["Port"];

  // The layers on top: the ini's, then the arguments'
  overlay(&p.settings, in.ini.settings);
  overlay(&p.settings, in.arguments.settings);
  overlay(&p.policy, in.ini.policy);
  overlay(&p.policy, in.arguments.policy);

  // Nobody to ask, and a mode that asks
  {
    std::string mode = p.settings.count("AccessMode")
                         ? p.settings["AccessMode"]
                         : (in.existing.settings.count("AccessMode")
                              ? in.existing.settings.at("AccessMode") : "");
    if (p.policy.count("AccessMode"))
      mode = p.policy["AccessMode"];
    if (answers && use == "Unattended" &&
        (isRequireMode(mode) ||
         (p.profileApplied && p.profile == Profile::Locked)))
      problem(problems, Conflict,
              "Use=Unattended can't go with Locked down or " + mode + ": with nobody at the "
              "PC to approve, nobody could ever connect (use Standard or "
              "Legacy, or Use=Both)");
  }

  // Passwords
  const bool pw = isSet(install, "Password");
  const bool hash = isSet(install, "PasswordHash");
  const bool classic = isSet(install, "LegacyPassword");
  const bool random = isOn(install, "RandomPassword");
  const bool accounts = isOn(install, "AccountsOnly");
  const bool empty = isOn(install, "AllowEmptyPassword");
  const bool roHash = isSet(install, "ReadOnlyPasswordHash");
  int ways = pw + hash + classic + random + accounts + empty;

  if (pw && hash)
    problem(problems, PasswordProblem,
            "Password and PasswordHash both given: use one");
  else if (ways > 1)
    problem(problems, PasswordProblem,
            "more than one way to set the password is given: use one of "
            "Password, PasswordHash, LegacyPassword, RandomPassword, "
            "AccountsOnly, AllowEmptyPassword");

  {
    // The shapes, whatever the profile
    if (pw) {
      size_t n = install["Password"].size();
      if (n < 8 || n > 255) {
        problem(problems, PasswordProblem,
                "Password must be 8 to 255 characters (the HeraldVNC "
                "password is meant to be long; Legacy's classic password "
                "is LegacyPassword, 8 characters at most)");
      }
    }
    if (classic) {
      size_t n = install["LegacyPassword"].size();
      if (n > 8) {
        problem(problems, PasswordProblem,
                "LegacyPassword is longer than 8 characters, which the "
                "classic VNC password can't hold (it would be cut short)");
      }
    }
    if (hash && !looksLikePasswordHash(install["PasswordHash"])) {
      problem(problems, PasswordProblem,
              "PasswordHash is not a HeraldVNC password hash (make one "
              "with the settings tool)");
    }
    if (roHash && !looksLikePasswordHash(install["ReadOnlyPasswordHash"])) {
      problem(problems, PasswordProblem,
              "ReadOnlyPasswordHash is not a HeraldVNC password hash");
    }
  }

  // A password made on the machine must be recorded somewhere, or nobody
  // would ever know it
  if (random && !isSet(install, "PasswordDir"))
    problem(problems, PasswordProblem,
            "RandomPassword=1 needs PasswordDir=, the folder where each "
            "machine's password is recorded");

  // The installer sets up the machine and the user in two runs: a password
  // made in each would differ, and the record would hold one the server
  // never takes. Fleets run as a service anyway.
  if (random && install.count("Mode") && install["Mode"] == "User")
    problem(problems, PasswordProblem,
            "RandomPassword needs Mode=Service (a user-mode install is set "
            "up in two parts, which would make two different passwords)");

  // Setup's /LOG records the command line it was given
  if (in.arguments.install.count("Password") ||
      in.arguments.install.count("LegacyPassword"))
    p.warnings.push_back(
      "a password on the command line can be read by other programs and is "
      "written to Setup's /LOG; give a PasswordHash, or the password in the "
      "ini file");

  if (p.profileApplied) {
    switch (p.profile) {
    case Profile::Locked:
      // AccountsOnly says what Locked down is anyway: a script that
      // always gives it and only changes the profile must not fail here
      if (ways - accounts || roHash)
        problem(problems, Conflict,
                "Locked down uses Windows accounts only, with no shared "
                "password: leave the password options out (or choose "
                "Standard)");
      else if (accounts)
        p.warnings.push_back(
          "AccountsOnly changes nothing with Locked down, which uses "
          "Windows accounts only already");
      p.password = PasswordKind::None;
      break;
    case Profile::Standard:
      if (classic || empty)
        problem(problems, Conflict,
                "LegacyPassword and AllowEmptyPassword are for the Legacy "
                "profile");
      else if (ways == 0)
        problem(problems, PasswordProblem,
                "Standard needs a password: give Password=, PasswordHash=, "
                "RandomPassword=1, or AccountsOnly=1 for Windows accounts "
                "only");
      if (pw) p.password = PasswordKind::Long;
      else if (hash) p.password = PasswordKind::Hash;
      else if (random) p.password = PasswordKind::Random;
      else if (accounts) {
        p.password = PasswordKind::Accounts;
        p.settings["RA2Login"] = "Account";
        p.settings["RequireUsername"] = "1";
      }
      break;
    case Profile::Legacy:
      if (pw || hash || accounts || roHash)
        problem(problems, PasswordProblem,
                "Legacy uses the classic password: give LegacyPassword= "
                "(8 characters at most), RandomPassword=1 or "
                "AllowEmptyPassword=1");
      else if (ways == 0)
        problem(problems, PasswordProblem,
                "Legacy needs LegacyPassword=, RandomPassword=1 or "
                "AllowEmptyPassword=1");
      if (classic) p.password = PasswordKind::Classic;
      else if (random) p.password = PasswordKind::ClassicRandom;
      else if (empty) {
        p.password = PasswordKind::Empty;
        // No password, and nothing to hide it: said, never quiet
        p.settings["SecurityTypes"] = "None";
        p.warnings.push_back(
          "No password and no encryption: anyone who can reach the port "
          "gets in");
      }
      p.warnings.push_back(
        "Legacy: the session is not encrypted and the classic password is "
        "only obfuscated");
      break;
    }
  } else {
    // An upgrade that keeps its profile: only what was given
    if (pw) p.password = PasswordKind::Long;
    else if (hash) p.password = PasswordKind::Hash;
    else if (classic) p.password = PasswordKind::Classic;
    else if (random) p.password = PasswordKind::Random;
    else if (accounts) p.password = PasswordKind::Accounts;
    else if (empty) p.password = PasswordKind::Empty;
  }

  if (pw) p.secret = install["Password"];
  if (classic) p.secret = install["LegacyPassword"];
  if (hash) p.hash = install["PasswordHash"];
  if (roHash) p.readOnlyHash = install["ReadOnlyPasswordHash"];

  // The options as they will be used, without the secrets
  for (const char* secret : {"Password", "PasswordHash", "ReadOnlyPasswordHash",
                             "LegacyPassword"})
    install.erase(secret);
  // Defaults for a fresh install; an upgrade that names nothing keeps what
  // it has, and so has nothing to fill in
  if (p.profileApplied) {
    if (!install.count("Port")) install["Port"] = "5900";
    if (!install.count("Mode")) install["Mode"] = "Service";
    if (!install.count("Autostart")) install["Autostart"] = "1";
  }
  if (!install.count("Profile") && p.profileApplied)
    install["Profile"] = profileName(p.profile);
  p.install = install;
  // A fresh install gets the default port; an upgrade keeps its own
  if (p.profileApplied && !p.settings.count("PortNumber"))
    p.settings["PortNumber"] = install["Port"];

  if (problems->size() != before)
    return false;
  *plan = p;
  return true;
}

void fillMissing(Layer* top, const Layer& lower)
{
  for (const auto& kv : lower.install)
    top->install.insert(kv);
  for (const auto& kv : lower.settings)
    top->settings.insert(kv);
  for (const auto& kv : lower.policy)
    top->policy.insert(kv);
}

// ---- export -------------------------------------------------------------

std::string exportIni(const Layer& settings)
{
  std::string out =
    "; HeraldVNC settings, exported from another machine.\r\n"
    "; Put this file next to the installer, or name it with /CONFIG=.\r\n"
    "; Nothing in it is secret; give the password options separately.\r\n";

  auto emit = [&](Section sec, const Values& vals) {
    std::string body;
    for (const KeyInfo* k : keys(sec)) {
      auto it = vals.find(k->name);
      if (it == vals.end() || !k->exportable || k->type == Type::Secret)
        continue;
      if (sec == Section::Settings && k->type == Type::Text &&
          lower(k->name) == "log")
        continue;
      body += std::string(k->name) + "=" + it->second + "\r\n";
    }
    if (!body.empty())
      out += std::string("\r\n[") + sectionName(sec) + "]\r\n" + body;
  };
  emit(Section::Install, settings.install);
  emit(Section::Settings, settings.settings);
  emit(Section::Policy, settings.policy);
  return out;
}

}
}
