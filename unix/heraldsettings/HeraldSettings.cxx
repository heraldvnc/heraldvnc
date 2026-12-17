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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <errno.h>
#include <fcntl.h>
#include <strings.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>

#include <core/Configuration.h>
#include <core/LogWriter.h>
#include <core/i18n.h>
#include <core/string.h>
#include <core/xdgdirs.h>

#include <HeraldSettings.h>

using namespace herald::settings;

static core::LogWriter vlog("Settings");

// The names the administrator's file sets, in lower case
static std::set<std::string> enforcedNames;

// Larger than any settings file needs to be
static const size_t MaxFileSize = 64 * 1024;

static std::string lower(const std::string& s)
{
  std::string r(s);
  std::transform(r.begin(), r.end(), r.begin(),
                 [](unsigned char c) { return (char)tolower(c); });
  return r;
}

static std::string trim(const std::string& s)
{
  size_t b = s.find_first_not_of(" \t\r");
  if (b == std::string::npos)
    return "";
  size_t e = s.find_last_not_of(" \t\r");
  return s.substr(b, e - b + 1);
}

// The parameter's own name, so that one setting is one entry whatever
// case the file uses
static std::string keyOf(const char* name)
{
  core::Parameter* p = core::Configuration::getParam(name);
  return lower(p ? p->getName() : name);
}

bool herald::settings::apply(const std::string& text, const char* source,
                             bool enforce, std::set<std::string>* enforced,
                             std::vector<Problem>* problems)
{
  bool ok = true;
  size_t pos = 0;
  int lineNo = 0;

  while (pos < text.size()) {
    size_t end = text.find('\n', pos);
    if (end == std::string::npos)
      end = text.size();
    std::string line = trim(text.substr(pos, end - pos));
    pos = end + 1;
    lineNo++;

    if (line.empty() || line[0] == '#')
      continue;

    std::string where = std::string(source) + ":" + std::to_string(lineNo);
    size_t eq = line.find('=');
    if (eq == std::string::npos || trim(line.substr(0, eq)).empty()) {
      problems->push_back({where, _("Expected Name=value"), true});
      ok = false;
      continue;
    }
    std::string name = trim(line.substr(0, eq));
    std::string value = trim(line.substr(eq + 1));

    if (!core::Configuration::getParam(name.c_str())) {
      problems->push_back({where,
                           core::format(_("Unknown setting %s, ignored"),
                                        name.c_str()),
                           false});
      continue;
    }

    std::string key = keyOf(name.c_str());
    if (!enforce && enforced->count(key)) {
      problems->push_back({where,
                           core::format(_("%s is set by %s; this value is "
                                          "ignored"),
                                        name.c_str(), systemFile()),
                           false});
      continue;
    }

    if (!core::Configuration::setParam(name.c_str(), value.c_str(),
                                       enforce)) {
      problems->push_back({where,
                           core::format(_("Invalid value for %s"),
                                        name.c_str()),
                           true});
      ok = false;
      continue;
    }

    if (enforce)
      enforced->insert(key);
  }

  return ok;
}

// Whether path and its folder can be changed only by their owner, who is
// root or (for the user's file) this user. The file is checked through
// the open descriptor, so a swap after the check doesn't help.
static bool rightOwner(const struct stat& st, bool system)
{
  return st.st_uid == 0 || (!system && st.st_uid == getuid());
}

static bool safeOwner(const struct stat& st, bool system)
{
  return rightOwner(st, system) && (st.st_mode & (S_IWGRP | S_IWOTH)) == 0;
}

// Why st isn't safe, for the log
static const char* unsafeWhy(const struct stat& st, bool system)
{
  if (!rightOwner(st, system))
    return system ? _("it is not owned by root") :
                    _("it is owned by another user");
  return _("others can change it");
}

// Reads one file: true with text filled, true with text empty when there
// is no such file, false (logged) when it can't be used
static bool readFile(const std::string& path, bool system, std::string* text)
{
  text->clear();

  std::string dir = path.substr(0, path.rfind('/'));
  struct stat dst;
  if (stat(dir.c_str(), &dst) == 0 && !safeOwner(dst, system)) {
    vlog.error(_("Not using %s: its folder is unsafe (%s)"),
               path.c_str(), unsafeWhy(dst, system));
    return false;
  }

  int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOCTTY);
  if (fd < 0) {
    if (errno == ENOENT || errno == ENOTDIR)
      return true;
    vlog.error(_("Unable to read %s: %s"), path.c_str(), strerror(errno));
    return false;
  }

  struct stat st;
  bool ok = fstat(fd, &st) == 0;
  if (ok && !S_ISREG(st.st_mode)) {
    vlog.error(_("Not using %s: it is not a regular file"), path.c_str());
    ok = false;
  } else if (ok && !safeOwner(st, system)) {
    vlog.error(_("Not using %s: %s"), path.c_str(), unsafeWhy(st, system));
    ok = false;
  } else if (ok && (size_t)st.st_size > MaxFileSize) {
    vlog.error(_("Not using %s: it is larger than %u bytes"),
               path.c_str(), (unsigned)MaxFileSize);
    ok = false;
  }

  if (ok) {
    char buf[4096];
    ssize_t n;
    while ((n = read(fd, buf, sizeof(buf))) > 0 &&
           text->size() <= MaxFileSize)
      text->append(buf, n);
    if (n < 0) {
      vlog.error(_("Unable to read %s: %s"), path.c_str(), strerror(errno));
      ok = false;
    }
  }

  close(fd);
  return ok;
}

bool herald::settings::loadFile(const std::string& path, bool system)
{
  std::string text;
  if (!readFile(path, system, &text))
    return false;
  if (text.empty())
    return true;

  std::vector<Problem> problems;
  std::set<std::string> before = enforcedNames;
  bool ok = apply(text, path.c_str(), system, &enforcedNames, &problems);

  for (const Problem& p : problems) {
    if (p.fatal)
      vlog.error("%s: %s", p.where.c_str(), p.text.c_str());
    else
      vlog.info("%s: %s", p.where.c_str(), p.text.c_str());
  }

  if (system) {
    // Names only: the values may be passwords' hashes
    std::string names;
    for (const std::string& k : enforcedNames) {
      if (before.count(k))
        continue;
      core::Parameter* p = core::Configuration::getParam(k.c_str());
      if (!names.empty())
        names += ", ";
      names += p ? p->getName() : k;
    }
    if (!names.empty())
      vlog.info(_("Enforced by %s: %s"), path.c_str(), names.c_str());
  } else {
    vlog.info(_("Read %s"), path.c_str());
  }

  return ok;
}

const char* herald::settings::systemFile()
{
  return HERALD_SYSCONFDIR "/heraldvnc/server";
}

std::string herald::settings::userFile()
{
  const char* dir = core::getvncconfigdir();
  return dir ? std::string(dir) + "/server" : std::string();
}

bool herald::settings::load()
{
  // The administrator's first, so that its values are locked before the
  // user's file and the command line come
  if (!loadFile(systemFile(), true))
    return false;

  std::string user = userFile();
  if (!user.empty() && !loadFile(user, false))
    return false;

  return true;
}

void herald::settings::checkArg(const char* arg)
{
  if (enforcedNames.empty() || arg[0] != '-')
    return;
  const char* name = arg + 1;
  if (*name == '-')
    name++;
  std::string n(name);
  n = n.substr(0, n.find('='));
  if (n.empty() || !core::Configuration::getParam(n.c_str()))
    return;
  if (enforcedNames.count(keyOf(n.c_str())))
    vlog.info(_("%s is set by %s; the command line's value is ignored"),
                n.c_str(), systemFile());
}

static bool notEmpty(const char* name)
{
  core::Parameter* p = core::Configuration::getParam(name);
  return p && !p->getValueStr().empty();
}

bool herald::settings::configured()
{
  // A HeraldVNC password, the classic one, or users for the Plain logins
  if (notEmpty("PasswordHash") || notEmpty("ReadOnlyPasswordHash") ||
      notEmpty("Password") || notEmpty("PlainUsers"))
    return true;

  core::Parameter* file = core::Configuration::getParam("PasswordFile");
  if (file && !file->getValueStr().empty() &&
      access(file->getValueStr().c_str(), R_OK) == 0)
    return true;

  // A security type without a password, chosen on purpose
  core::Parameter* types = core::Configuration::getParam("SecurityTypes");
  if (types) {
    std::string list = lower(types->getValueStr());
    size_t pos = 0;
    while (pos <= list.size()) {
      size_t end = list.find(',', pos);
      if (end == std::string::npos)
        end = list.size();
      std::string t = trim(list.substr(pos, end - pos));
      if (t == "none" || t == "tlsnone" || t == "x509none")
        return true;
      pos = end + 1;
    }
  }

  return false;
}

void herald::settings::logNotConfigured(const char* program)
{
  vlog.info(_("No password and no users are set, so %s does not start. "
                "Set PasswordHash (made by heraldvnc-passwd) or PlainUsers "
                "in %s or %s."),
              program, userFile().c_str(), systemFile());
}
