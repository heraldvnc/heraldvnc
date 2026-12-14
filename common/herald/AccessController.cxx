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

// -=- AccessController.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <ctype.h>
#include <string.h>

#include <algorithm>

#include <herald/AccessController.h>

using namespace herald::access;

static const char* modeNames[] = {
  "Unattended", "NotifyOnly", "AllowUnlessRefused", "RequireViewOnly",
  "RequireReject"
};

const char* herald::access::modeName(Mode mode)
{
  return modeNames[(int)mode];
}

// Code points not to show in a name: they could hide or reorder what's
// around them (bidi controls and isolates, zero-width characters, the
// byte order mark)
static bool hiddenCodePoint(uint32_t c)
{
  return (c == 0x061c) || (c == 0x180e) ||
         ((c >= 0x200b) && (c <= 0x200f)) ||
         ((c >= 0x202a) && (c <= 0x202e)) ||
         ((c >= 0x2060) && (c <= 0x206f)) || (c == 0xfeff);
}

std::string herald::access::cleanName(const std::string& name)
{
  static const size_t MaxChars = 64;
  std::string out;
  size_t chars = 0;
  size_t i = 0;

  while (i < name.size()) {
    unsigned char b = name[i];
    uint32_t c;
    size_t len;
    bool bad = false;

    // Decode one UTF-8 sequence; anything malformed counts as U+FFFD
    if (b < 0x80) {
      c = b; len = 1;
    } else if ((b & 0xe0) == 0xc0) {
      c = b & 0x1f; len = 2;
    } else if ((b & 0xf0) == 0xe0) {
      c = b & 0x0f; len = 3;
    } else if ((b & 0xf8) == 0xf0) {
      c = b & 0x07; len = 4;
    } else {
      // A continuation byte or 0xf8...0xff can't start a character
      c = 0xfffd; len = 1; bad = true;
    }
    if ((len > 1) && (i + len > name.size()))
      bad = true;
    for (size_t k = 1; !bad && (k < len); k++) {
      unsigned char cb = name[i + k];
      if ((cb & 0xc0) != 0x80)
        bad = true;
      else
        c = (c << 6) | (cb & 0x3f);
    }
    if (!bad && (len > 1) &&
        ((c < (len == 2 ? 0x80u : len == 3 ? 0x800u : 0x10000u)) ||
         (c > 0x10ffff) || ((c >= 0xd800) && (c <= 0xdfff))))
      bad = true;
    if (bad) {
      c = 0xfffd;
      len = 1;
    }

    std::string piece = bad ? std::string("\xef\xbf\xbd") :
                              name.substr(i, len);
    i += len;

    // Control characters (C0, DEL, C1) and the invisible ones
    if ((c < 0x20) || ((c >= 0x7f) && (c < 0xa0)) || hiddenCodePoint(c))
      continue;
    // Spaces at the start don't show either
    if (out.empty() && (c == ' '))
      continue;

    if (chars == MaxChars) {
      out += "\xe2\x80\xa6";  // ...
      break;
    }
    out += piece;
    chars++;
  }

  while (!out.empty() && (out.back() == ' '))
    out.pop_back();
  return out;
}

std::string herald::access::label(const Identity& who)
{
  if (who.user.empty() || !who.unverified)
    return who.user;
  return who.user + " (unverified)";
}

bool herald::access::parseMode(const std::string& name, Mode* mode)
{
  std::string s(name);

  // "requirereject " is still clearly RequireReject; anything else
  // unknown is left to the caller, who must not pick a weaker mode
  s.erase(0, s.find_first_not_of(" \t"));
  s.erase(s.find_last_not_of(" \t") + 1);
  for (int i = 0; i < 5; i++) {
    const char* n = modeNames[i];
    size_t j;

    if (s.size() != strlen(n))
      continue;
    for (j = 0; j < s.size(); j++) {
      if (tolower((unsigned char)s[j]) != tolower((unsigned char)n[j]))
        break;
    }
    if (j == s.size()) {
      *mode = (Mode)i;
      return true;
    }
  }
  return false;
}

static int clamp(int v, int lo, int hi)
{
  return v < lo ? lo : (v > hi ? hi : v);
}

Controller::Controller()
  : raised(Mode::Unattended), haveRaised(false), local(Local::Active),
    indicator(true),
    nextPromptId(1)
{
}

void Controller::setConfig(const Config& config_)
{
  config = config_;
  config.allowSeconds = clamp(config.allowSeconds, 3, 60);
  config.promptSeconds = clamp(config.promptSeconds, 10, 120);
  config.approvalMinutes = clamp(config.approvalMinutes, 1,
                                 MaxApprovalMinutes);
  config.cooldownSeconds = clamp(config.cooldownSeconds, 3, 600);
}

bool Controller::raiseMode(Mode mode)
{
  // Never below what the administrator set
  if (mode < config.mode)
    return false;
  raised = mode;
  haveRaised = true;
  audit(std::string("The local user set the access mode to ") +
        modeName(mode) + " for this session");
  return true;
}

void Controller::clearRaisedMode()
{
  haveRaised = false;
}

Mode Controller::effectiveMode() const
{
  if (haveRaised && raised > config.mode)
    return raised;
  return config.mode;
}

void Controller::newSession()
{
  approvals.clear();
  grace.clear();
  cooldowns.clear();
  haveRaised = false;
}

std::string Controller::userKey(const Identity& who)
{
  // Users without a name are never grouped (HV-APP-12), and a name the
  // server didn't check is as good as none. A read-only login stands on
  // its own too: an approval to watch must not become one to control.
  if (who.user.empty() || who.unverified || who.viewOnly)
    return "";
  return who.user + "\n" + who.address;
}

std::string Controller::cooldownKey(const Identity& who)
{
  // Otherwise a refused client could pick a new name each time
  if (who.user.empty() || who.unverified)
    return "address\n" + who.address;
  return "user\n" + who.user + "\n" + who.address;
}

std::string Controller::describe(const Identity& who) const
{
  std::string name = label(who);
  return (name.empty() ? std::string("Unknown Remote User") : name) +
         " at " + who.address;
}

std::string Controller::describe(uint64_t id) const
{
  auto c = conns.find(id);
  if (c == conns.end())
    return "an unknown connection";
  return describe(c->second.who);
}

void Controller::audit(const std::string& text)
{
  auditLog.push_back(text);
}

std::vector<std::string> Controller::takeAudit()
{
  std::vector<std::string> out;
  out.swap(auditLog);
  return out;
}

bool Controller::promptVisible() const
{
  // The lock and logon screens show the server's own prompt; a UAC
  // prompt covers everything; without the indicator there is no prompt
  return (local != Local::SecureDesktop) && indicator &&
         !((local == Local::Locked) && !config.promptOnLockScreen);
}

uint64_t Controller::newPrompt(uint64_t conn, const Identity& who,
                               bool require, bool expiring, uint64_t now)
{
  uint64_t id = nextPromptId++;
  PromptState& p = promptStates[id];
  int seconds = require ? config.promptSeconds : config.allowSeconds;

  p.who = who;
  p.key = userKey(who);
  p.require = require;
  p.expiring = expiring;
  p.conns.push_back(conn);
  if (expiring) {
    // Until the approval ends, whatever the desktop shows
    p.deadline = conns[conn].approvedUntil;
    p.paused = false;
    p.remaining = 0;
  } else if (promptVisible()) {
    p.deadline = now + seconds * 1000;
    p.paused = false;
    p.remaining = 0;
  } else {
    p.deadline = 0;
    p.paused = true;
    p.remaining = seconds * 1000;
  }
  conns[conn].prompt = id;
  return id;
}

void Controller::endPrompt(uint64_t prompt)
{
  auto p = promptStates.find(prompt);
  if (p == promptStates.end())
    return;
  for (uint64_t id : p->second.conns) {
    auto c = conns.find(id);
    if ((c != conns.end()) && (c->second.prompt == prompt))
      c->second.prompt = 0;
  }
  promptStates.erase(p);
}

void Controller::grant(uint64_t id, int periodMinutes, uint64_t now,
                       std::vector<Action>* actions)
{
  auto it = conns.find(id);
  if ((it == conns.end()) || (it->second.state == State::Gone))
    return;
  Conn& c = it->second;

  // A read-only login can't have control: approved, it watches
  if (c.who.viewOnly) {
    if (c.state == State::Held)
      actions->push_back({Action::AcceptViewOnly, id, ""});
    c.state = State::ViewOnly;
    c.waiting = false;
    return;
  }

  if (effectiveMode() >= Mode::RequireViewOnly) {
    int minutes = periodMinutes > 0 ?
                  clamp(periodMinutes, 1, MaxApprovalMinutes) :
                  config.approvalMinutes;
    c.approvedUntil = now + (uint64_t)minutes * 60000;
    std::string key = userKey(c.who);
    if (!key.empty())
      approvals[key] = c.approvedUntil;
  }

  if (c.state == State::Held)
    actions->push_back({Action::Accept, id, ""});
  else if (c.state == State::ViewOnly)
    actions->push_back({Action::GrantControl, id, ""});
  c.state = State::Control;
  c.waiting = false;
}

void Controller::refuse(uint64_t id, const std::string& reason, uint64_t now,
                        std::vector<Action>* actions)
{
  auto it = conns.find(id);
  if (it == conns.end())
    return;
  Conn& c = it->second;

  actions->push_back({c.state == State::Held ? Action::Reject :
                      Action::Disconnect, id, reason});
  c.state = State::Gone;
  startCooldown(c.who, now);
}

void Controller::startCooldown(const Identity& who, uint64_t now)
{
  // Users without a name may share an address (all of Guacamole without
  // the extension), so theirs is short (HV-APP-6)
  int seconds = config.cooldownSeconds;
  if (who.user.empty() || who.unverified)
    seconds = std::min(seconds, UnnamedCooldownCapSeconds);
  cooldowns[cooldownKey(who)] = now + (uint64_t)seconds * 1000;
}

void Controller::notApproved(uint64_t id, const std::string& reason,
                             std::vector<Action>* actions)
{
  auto it = conns.find(id);
  if ((it == conns.end()) || (it->second.state == State::Gone))
    return;
  Conn& c = it->second;

  c.approvedUntil = 0;
  std::string key = userKey(c.who);
  if (!key.empty())
    approvals.erase(key);

  if (effectiveMode() == Mode::RequireReject) {
    actions->push_back({c.state == State::Held ? Action::Reject :
                        Action::Disconnect, id, reason});
    c.state = State::Gone;
    return;
  }

  if (c.state == State::Control)
    actions->push_back({Action::MakeViewOnly, id, reason});
  c.state = State::ViewOnly;
  c.waiting = true;
}

std::vector<Action> Controller::connected(uint64_t id, const Identity& who,
                                          uint64_t now)
{
  std::vector<Action> actions;
  Mode mode = effectiveMode();
  std::string key = userKey(who);
  Conn& c = conns[id];

  c.who = who;
  c.state = State::Gone;

  if (config.requireUserName && (who.user.empty() || who.unverified)) {
    audit("Refused " + describe(who) + ": no user name");
    actions.push_back({Action::Reject, id,
                       "This computer only accepts connections with a "
                       "user name"});
    return actions;
  }

  // Attempts during a cool-down don't extend it
  auto cd = cooldowns.find(cooldownKey(who));
  if ((cd != cooldowns.end()) && (cd->second > now)) {
    int left = (cd->second - now + 999) / 1000;
    audit("Refused " + describe(who) + " during the cool-down (" +
          std::to_string(left) + " s left)");
    actions.push_back({Action::Reject, id,
                       "The local user refused the connection; try again in " +
                       std::to_string(left) + " seconds"});
    return actions;
  }

  // Nothing on the screen would say so (D47): wait for it
  if (!indicator) {
    audit(describe(who) + " is waiting for the notifications to come back");
    c.state = State::Held;
    c.heldForIndicator = true;
    c.heldSince = now;
    return actions;
  }

  // A read-only login can only watch, whatever the mode would give: no
  // question or timer about control it can't have. Where even watching
  // needs an approval (Require and reject) it is asked about below like
  // anyone else, and approved it watches (grant()).
  if (who.viewOnly && (mode < Mode::RequireReject)) {
    audit(describe(who) + " connected view-only (a read-only login, " +
          modeName(mode) + ")");
    c.state = State::ViewOnly;
    actions.push_back({Action::AcceptViewOnly, id, ""});
    return actions;
  }

  if (mode <= Mode::NotifyOnly) {
    audit(describe(who) + " connected with control (" + modeName(mode) + ")");
    c.state = State::Control;
    actions.push_back({Action::Accept, id, ""});
    return actions;
  }

  // Back within a minute: keep what they had (R8). Not if the mode is
  // stricter now than when they had control, and not under Require,
  // where only a running approval gives control (below).
  auto g = grace.find(key);
  if (!key.empty() && (g != grace.end()) && (g->second.until > now) &&
      (mode <= g->second.mode) && (mode < Mode::RequireViewOnly)) {
    audit(describe(who) + " reconnected within the grace period");
    c.state = State::Control;
    actions.push_back({Action::Accept, id, ""});
    return actions;
  }

  // Require: this user's approval is still running (HV-APP-4)
  auto a = approvals.find(key);
  if ((mode >= Mode::RequireViewOnly) && !key.empty() &&
      (a != approvals.end()) && (a->second > now)) {
    audit(describe(who) + " connected with control (approval running)");
    c.state = State::Control;
    c.approvedUntil = a->second;
    actions.push_back({Action::Accept, id, ""});
    return actions;
  }

  // Nobody to ask (HV-APP-14, D86): Require doesn't prompt on the lock or
  // logon screen. Both kinds let the remote user watch it (that is all
  // there is to see) and ask whoever unlocks or signs in.
  bool nobody = (local == Local::Locked) || (local == Local::NobodySignedIn);
  if (nobody && (mode >= Mode::RequireViewOnly)) {
    audit(describe(who) + " connected view-only: nobody to approve it until "
          "the screen is unlocked");
    c.state = State::ViewOnly;
    c.waiting = true;
    c.askOnUnlock = true;
    actions.push_back({Action::AcceptViewOnly, id, ""});
    return actions;
  }

  // Allow Unless Refused where nothing can ask on the lock screen (Linux,
  // D86): the screen is locked, so nobody is using the computer to
  // refuse. In at once; the notice shows when someone unlocks it.
  if ((local == Local::Locked) && !config.promptOnLockScreen &&
      (mode == Mode::AllowUnlessRefused)) {
    audit(describe(who) + " connected with control: the screen is locked, "
          "nobody is using the computer to refuse");
    c.state = State::Control;
    actions.push_back({Action::Accept, id, ""});
    return actions;
  }

  bool require = mode >= Mode::RequireViewOnly;

  // The same user already waiting: one answer covers both
  if (!key.empty()) {
    for (auto& p : promptStates) {
      if ((p.second.key == key) && !p.second.expiring) {
        p.second.conns.push_back(id);
        c.prompt = p.first;
        audit(describe(who) + " connected again while waiting for an "
              "answer");
        if (mode == Mode::RequireReject) {
          c.state = State::Held;
        } else {
          c.state = State::ViewOnly;
          actions.push_back({Action::AcceptViewOnly, id, ""});
        }
        return actions;
      }
    }
  }

  int pending = 0;
  for (const auto& p : promptStates) {
    if (!p.second.expiring)
      pending++;
  }
  if (pending >= MaxPending) {
    audit("Refused " + describe(who) + ": too many requests waiting");
    actions.push_back({Action::Reject, id,
                       "Too many connection requests are waiting; try again "
                       "later"});
    return actions;
  }

  newPrompt(id, who, require, false, now);
  if (mode == Mode::RequireReject) {
    audit(describe(who) + " is waiting for approval");
    c.state = State::Held;
  } else {
    audit(describe(who) + " connected view-only, waiting for " +
          (require ? "approval" : "the timer or an answer"));
    c.state = State::ViewOnly;
    actions.push_back({Action::AcceptViewOnly, id, ""});
  }
  return actions;
}

void Controller::disconnected(uint64_t id, uint64_t now)
{
  auto it = conns.find(id);
  if (it == conns.end())
    return;
  Conn& c = it->second;

  std::string key = userKey(c.who);
  if ((c.state == State::Control) && !key.empty())
    grace[key] = {now + (uint64_t)ReconnectGraceSeconds * 1000,
                  effectiveMode()};

  leavePrompt(id);
  conns.erase(it);
}

void Controller::localDisconnect(uint64_t id, uint64_t now)
{
  auto it = conns.find(id);
  if ((it == conns.end()) || (it->second.state == State::Gone))
    return;
  Conn& c = it->second;

  audit("The local user disconnected " + describe(c.who));
  leavePrompt(id);
  c.state = State::Gone;
  c.waiting = false;
  startCooldown(c.who, now);

  // Other connections of the same user keep control they have, but a
  // later reconnection doesn't get it back without asking
  std::string key = userKey(c.who);
  if (!key.empty())
    grace.erase(key);
}

void Controller::leavePrompt(uint64_t id)
{
  auto it = conns.find(id);
  if ((it == conns.end()) || !it->second.prompt)
    return;

  auto p = promptStates.find(it->second.prompt);
  it->second.prompt = 0;
  if (p == promptStates.end())
    return;
  auto& v = p->second.conns;
  v.erase(std::remove(v.begin(), v.end(), id), v.end());
  if (v.empty())
    promptStates.erase(p);
}

std::vector<Action> Controller::answer(uint64_t promptId, bool approve,
                                       int periodMinutes, uint64_t now)
{
  std::vector<Action> actions;
  auto p = promptStates.find(promptId);
  if (p == promptStates.end())
    return actions;

  std::vector<uint64_t> ids = p->second.conns;
  bool expiring = p->second.expiring;
  Identity who = p->second.who;
  endPrompt(promptId);

  if (approve) {
    int minutes = periodMinutes > 0 ? periodMinutes : config.approvalMinutes;
    audit("The local user approved " + describe(who) +
          (who.viewOnly ? std::string(" to watch (a read-only login)") :
           effectiveMode() >= Mode::RequireViewOnly ?
           " for " + std::to_string(minutes) + " minutes" : ""));
    for (uint64_t id : ids)
      grant(id, periodMinutes, now, &actions);
  } else if (expiring) {
    audit("The local user didn't renew the approval of " + describe(who));
    for (uint64_t id : ids)
      notApproved(id, "The local user ended the approval", &actions);
  } else {
    audit("The local user refused " + describe(who));
    for (uint64_t id : ids)
      refuse(id, "The local user refused the connection", now, &actions);
  }
  return actions;
}

std::vector<Action> Controller::approveWaiting(uint64_t id, int periodMinutes,
                                               uint64_t now)
{
  std::vector<Action> actions;
  auto it = conns.find(id);
  if ((it == conns.end()) || !it->second.waiting)
    return actions;
  audit("The local user gave control to " + describe(id));
  grant(id, periodMinutes, now, &actions);
  return actions;
}

std::vector<Action> Controller::localGrant(uint64_t id, uint64_t now)
{
  std::vector<Action> actions;
  auto it = conns.find(id);
  if ((it == conns.end()) || (it->second.state == State::Gone) ||
      (it->second.state == State::Control) || it->second.heldForIndicator ||
      it->second.who.viewOnly)
    return actions;
  audit("The local user gave control to " + describe(id));
  leavePrompt(id);
  grant(id, 0, now, &actions);
  return actions;
}

std::vector<Action> Controller::localViewOnly(uint64_t id, uint64_t now)
{
  std::vector<Action> actions;
  auto it = conns.find(id);
  if ((it == conns.end()) || (it->second.state != State::Control))
    return actions;
  Conn& c = it->second;
  audit("The local user made " + describe(id) + " view-only");
  c.approvedUntil = 0;
  std::string key = userKey(c.who);
  if (!key.empty())
    approvals.erase(key);
  actions.push_back({Action::MakeViewOnly, id,
                     "The local user made the connection view-only"});
  c.state = State::ViewOnly;
  // Can be given control again from the tray
  c.waiting = true;
  (void)now;
  return actions;
}

bool Controller::hasControl(uint64_t id) const
{
  auto it = conns.find(id);
  return (it != conns.end()) && (it->second.state == State::Control);
}

std::vector<Action> Controller::connectedOut(uint64_t id, const Identity& who,
                                             uint64_t now)
{
  std::vector<Action> actions;
  Conn& c = conns[id];

  c.who = who;
  c.state = State::Held;
  if (!indicator) {
    audit("A connection to the listening viewer at " + who.address +
          " waits for the notifications to come back");
    c.heldForIndicator = true;
    c.outgoing = true;
    c.heldSince = now;
    return actions;
  }
  audit("The local user connected to the listening viewer at " +
        who.address);
  c.state = State::Control;
  actions.push_back({Action::Accept, id, ""});
  return actions;
}

void Controller::holdPrompt(uint64_t promptId, uint64_t now)
{
  auto it = promptStates.find(promptId);
  // An approval that is running out doesn't wait for anyone
  if ((it == promptStates.end()) || it->second.expiring)
    return;
  PromptState& p = it->second;
  p.heldUntil = now + HoldMs;
  if (!p.paused) {
    p.remaining = p.deadline > now ? (int64_t)(p.deadline - now) : 0;
    p.paused = true;
  }
}

void Controller::pausePrompts(uint64_t now)
{
  for (auto& p : promptStates) {
    if (p.second.paused || p.second.expiring)
      continue;
    p.second.remaining = p.second.deadline > now ?
                         (int64_t)(p.second.deadline - now) : 0;
    p.second.paused = true;
  }
}

void Controller::resumePrompts(uint64_t now)
{
  for (auto& p : promptStates) {
    if (!p.second.paused || p.second.heldUntil)
      continue;
    p.second.deadline = now + p.second.remaining;
    p.second.paused = false;
  }
}

std::vector<Action> Controller::setLocal(Local newLocal, uint64_t now)
{
  std::vector<Action> actions;
  Local old = local;
  bool wasVisible = promptVisible();
  local = newLocal;

  if (newLocal == old)
    return actions;

  // A countdown nobody can see doesn't count (R4)
  if (wasVisible && !promptVisible())
    pausePrompts(now);
  else if (!wasVisible && promptVisible())
    resumePrompts(now);

  bool nobodyNow = (newLocal == Local::Locked) ||
                   (newLocal == Local::NobodySignedIn);
  bool nobodyBefore = (old == Local::Locked) ||
                      (old == Local::NobodySignedIn);

  // Require prompts aren't answered on the lock screen (HV-APP-14): the
  // remote user watches it view-only and is asked about on unlock (D86)
  if (nobodyNow) {
    std::vector<uint64_t> ended;
    for (auto& p : promptStates) {
      if (p.second.require && !p.second.expiring)
        ended.push_back(p.first);
    }
    for (uint64_t pid : ended) {
      std::vector<uint64_t> ids = promptStates[pid].conns;
      audit("Nobody is at the computer to approve " +
            describe(promptStates[pid].who) + ": asking on unlock");
      endPrompt(pid);
      for (uint64_t id : ids) {
        auto it = conns.find(id);
        if ((it == conns.end()) || (it->second.state == State::Gone))
          continue;
        if (it->second.state == State::Held)
          actions.push_back({Action::AcceptViewOnly, id, ""});
        it->second.state = State::ViewOnly;
        it->second.waiting = true;
        it->second.askOnUnlock = true;
      }
    }
  }

  // Locked where nothing can ask (Linux, D86): nobody is left to refuse
  // the Allow Unless Refused questions, so they are let in, as the timer
  // would have done
  if ((newLocal == Local::Locked) && !config.promptOnLockScreen) {
    std::vector<uint64_t> due;
    for (const auto& p : promptStates) {
      if (!p.second.require && !p.second.expiring)
        due.push_back(p.first);
    }
    for (uint64_t pid : due) {
      PromptState p = promptStates[pid];
      endPrompt(pid);
      audit(describe(p.who) + " got control: the screen was locked, nobody "
            "is using the computer to refuse");
      for (uint64_t id : p.conns)
        grant(id, 0, now, &actions);
    }
  }

  // Someone is back: ask about whoever is waiting for control
  if (!nobodyNow && nobodyBefore &&
      (effectiveMode() >= Mode::RequireViewOnly)) {
    for (auto& c : conns) {
      if (c.second.waiting && (c.second.state == State::ViewOnly) &&
          !c.second.prompt) {
        std::string key = userKey(c.second.who);
        bool joined = false;
        for (auto& p : promptStates) {
          if (!key.empty() && (p.second.key == key) && !p.second.expiring) {
            p.second.conns.push_back(c.first);
            c.second.prompt = p.first;
            p.second.afterUnlock |= c.second.askOnUnlock;
            joined = true;
            break;
          }
        }
        if (!joined) {
          uint64_t pid = newPrompt(c.first, c.second.who, true, false, now);
          promptStates[pid].afterUnlock = c.second.askOnUnlock;
        }
        c.second.askOnUnlock = false;
      }
    }
  }

  return actions;
}

std::vector<Action> Controller::setIndicator(bool up, uint64_t now)
{
  std::vector<Action> actions;
  bool wasVisible = promptVisible();

  if (up == indicator)
    return actions;
  indicator = up;

  // A countdown nobody can see doesn't count (R4)
  if (wasVisible && !promptVisible())
    pausePrompts(now);
  else if (!wasVisible && promptVisible())
    resumePrompts(now);

  if (!up) {
    audit("The notifications on this computer stopped: remote users are "
          "view-only until they are back");
    for (auto& c : conns) {
      if (c.second.state != State::Control)
        continue;
      actions.push_back({Action::MakeViewOnly, c.first,
                         "The notifications on this computer have stopped"});
      c.second.state = State::ViewOnly;
      c.second.lostControl = true;
    }
    return actions;
  }

  audit("The notifications on this computer are back");

  // Control back for those who had it, unless an approval ran out
  for (auto& c : conns) {
    Conn& conn = c.second;
    if (!conn.lostControl)
      continue;
    conn.lostControl = false;
    if ((conn.state == State::ViewOnly) &&
        (!conn.approvedUntil || (conn.approvedUntil > now))) {
      actions.push_back({Action::GrantControl, c.first, ""});
      conn.state = State::Control;
    }
  }

  // Those who waited now connect as if they had just arrived
  std::vector<std::pair<uint64_t, Identity>> held;
  for (const auto& c : conns) {
    if ((c.second.state == State::Held) && c.second.heldForIndicator)
      held.push_back({c.first, c.second.who});
  }
  for (const auto& h : held) {
    bool outgoing = conns[h.first].outgoing;
    conns.erase(h.first);
    std::vector<Action> more = outgoing ? connectedOut(h.first, h.second, now)
                                        : connected(h.first, h.second, now);
    actions.insert(actions.end(), more.begin(), more.end());
  }

  return actions;
}

std::vector<Action> Controller::tick(uint64_t now)
{
  std::vector<Action> actions;

  // The user stopped choosing (or the agent stopped saying so): the
  // countdown goes on from where it stood, if anyone can see the prompt
  for (auto& p : promptStates) {
    if (p.second.heldUntil && (p.second.heldUntil <= now)) {
      p.second.heldUntil = 0;
      if (p.second.paused && promptVisible()) {
        p.second.deadline = now + p.second.remaining;
        p.second.paused = false;
      }
    }
  }

  // Waited too long for the notifications
  for (auto& c : conns) {
    Conn& conn = c.second;
    if ((conn.state != State::Held) || !conn.heldForIndicator ||
        (now - conn.heldSince < (uint64_t)config.promptSeconds * 1000))
      continue;
    audit("Refused " + describe(conn.who) + ": the notifications didn't "
          "come back in time");
    actions.push_back({Action::Reject, c.first,
                       "The notifications on this computer aren't running; "
                       "try again later"});
    conn.state = State::Gone;
  }

  // Prompts whose time is up
  std::vector<uint64_t> due;
  for (const auto& p : promptStates) {
    if (!p.second.paused && (p.second.deadline <= now))
      due.push_back(p.first);
  }
  for (uint64_t pid : due) {
    PromptState p = promptStates[pid];
    endPrompt(pid);
    if (!p.require) {
      audit(describe(p.who) + " got control: the timer ran out");
      for (uint64_t id : p.conns)
        grant(id, 0, now, &actions);
    } else if (p.expiring) {
      audit("The approval of " + describe(p.who) + " expired");
      for (uint64_t id : p.conns)
        notApproved(id, "The approval has expired", &actions);
    } else if (p.afterUnlock) {
      // Let in to watch the lock screen until someone could answer, and
      // nobody did (D86)
      audit(describe(p.who) + " wasn't approved in time after the screen "
            "was unlocked: disconnected");
      for (uint64_t id : p.conns) {
        auto it = conns.find(id);
        if ((it == conns.end()) || (it->second.state == State::Gone))
          continue;
        it->second.approvedUntil = 0;
        actions.push_back({it->second.state == State::Held ? Action::Reject :
                           Action::Disconnect, id,
                           "The local user didn't approve the connection in "
                           "time"});
        it->second.state = State::Gone;
      }
    } else {
      audit(describe(p.who) + " wasn't approved in time");
      for (uint64_t id : p.conns)
        notApproved(id, "The local user didn't approve the connection in "
                    "time", &actions);
    }
  }

  // Approvals that end soon get asked about again, and ones that have
  // ended take control away
  for (auto& c : conns) {
    Conn& conn = c.second;
    if ((conn.state != State::Control) || !conn.approvedUntil)
      continue;
    if (conn.approvedUntil <= now) {
      audit("The approval of " + describe(conn.who) + " expired");
      notApproved(c.first, "The approval has expired", &actions);
    } else if (!conn.prompt &&
               (conn.approvedUntil - now <=
                (uint64_t)ExpiryWarningSeconds * 1000)) {
      std::string key = userKey(conn.who);
      bool joined = false;
      for (auto& p : promptStates) {
        if (!key.empty() && (p.second.key == key) && p.second.expiring) {
          p.second.conns.push_back(c.first);
          conn.prompt = p.first;
          joined = true;
          break;
        }
      }
      if (!joined) {
        audit("Asking whether " + describe(conn.who) + " may keep control");
        newPrompt(c.first, conn.who, true, true, now);
      }
    }
  }

  // Forget what has run out
  for (auto it = cooldowns.begin(); it != cooldowns.end();)
    it = (it->second <= now) ? cooldowns.erase(it) : std::next(it);
  for (auto it = grace.begin(); it != grace.end();)
    it = (it->second.until <= now) ? grace.erase(it) : std::next(it);
  for (auto it = approvals.begin(); it != approvals.end();)
    it = (it->second <= now) ? approvals.erase(it) : std::next(it);

  // Connections we've ended are gone as far as we're concerned
  for (auto it = conns.begin(); it != conns.end();)
    it = (it->second.state == State::Gone) ? conns.erase(it) : std::next(it);

  return actions;
}

uint64_t Controller::nextDeadline() const
{
  uint64_t next = 0;
  auto consider = [&next](uint64_t t) {
    if (t && (!next || t < next))
      next = t;
  };

  for (const auto& p : promptStates) {
    if (!p.second.paused)
      consider(p.second.deadline);
    consider(p.second.heldUntil);
  }
  for (const auto& c : conns) {
    if ((c.second.state == State::Held) && c.second.heldForIndicator)
      consider(c.second.heldSince + (uint64_t)config.promptSeconds * 1000);
  }
  for (const auto& c : conns) {
    if ((c.second.state == State::Control) && c.second.approvedUntil) {
      uint64_t warn = c.second.approvedUntil >
                      (uint64_t)ExpiryWarningSeconds * 1000 ?
                      c.second.approvedUntil - ExpiryWarningSeconds * 1000 : 1;
      consider(c.second.prompt ? c.second.approvedUntil : warn);
    }
  }
  return next;
}

std::vector<Prompt> Controller::prompts(uint64_t now) const
{
  std::vector<Prompt> out;
  for (const auto& p : promptStates) {
    int64_t ms = p.second.paused ? p.second.remaining :
                 (p.second.deadline > now ?
                  (int64_t)(p.second.deadline - now) : 0);
    Identity shown = p.second.who;
    shown.user = label(shown);
    out.push_back({p.first, shown, (int)p.second.conns.size(),
                   p.second.require, p.second.expiring,
                   (int)((ms + 999) / 1000), p.second.paused,
                   p.second.heldUntil != 0});
  }
  return out;
}

std::vector<std::pair<uint64_t, Identity>> Controller::waiting() const
{
  std::vector<std::pair<uint64_t, Identity>> out;
  for (const auto& c : conns) {
    if (c.second.waiting && (c.second.state == State::ViewOnly) &&
        !c.second.prompt) {
      Identity shown = c.second.who;
      shown.user = label(shown);
      out.push_back({c.first, shown});
    }
  }
  return out;
}
