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

// -=- AccessController.h
//
// Decides who gets in and what they may do (D21, D36; HV-APP-1...18):
//
//   Unattended PC        everyone gets control, no prompts
//   Notify Only          everyone gets control, the notifications say so
//   Allow Unless Refused view-only at once, control when the local user
//                        approves or the timer runs out; Refuse disconnects
//   Require (view-only)  view-only until the local user approves
//   Require (reject)     no connection until the local user approves
//
// in that order of strictness. It knows nothing about sockets or windows:
// the server tells it what happens (connections, answers, the local
// session's state, time passing) and carries out the actions it returns.
// Times are milliseconds from any steady clock that keeps running while
// the computer sleeps.

#ifndef __HERALD_ACCESS_CONTROLLER_H__
#define __HERALD_ACCESS_CONTROLLER_H__

#include <stdint.h>

#include <map>
#include <string>
#include <vector>

namespace herald {
  namespace access {

    // In order of strictness
    enum class Mode {
      Unattended = 0,
      NotifyOnly = 1,
      AllowUnlessRefused = 2,
      RequireViewOnly = 3,
      RequireReject = 4
    };

    const char* modeName(Mode mode);
    // Accepts the names modeName() gives; false for anything else
    bool parseMode(const std::string& name, Mode* mode);

    struct Config {
      Mode mode = Mode::AllowUnlessRefused;
      int allowSeconds = 10;      // Allow Unless Refused timer, 3-60
      int promptSeconds = 30;     // Require prompt, 10-120
      int approvalMinutes = 60;   // the drop-down's default, up to 24 h
      int cooldownSeconds = 10;   // after a refusal, 3 s - 10 min
      bool requireUserName = false;
      // Whether somebody can answer on the lock screen (Windows: the
      // server asks there itself). If not (Linux), a locked screen means
      // nobody is using the computer (D86): Allow Unless Refused lets the
      // remote user in at once, with no question nobody would see, and
      // Require asks whoever unlocks it.
      bool promptOnLockScreen = true;
    };

    // The local session
    enum class Local {
      Active,          // a user is signed in and their desktop is showing
      Locked,          // the lock screen
      NobodySignedIn,  // the logon screen
      SecureDesktop    // a UAC prompt over the user's desktop
    };

    struct Identity {
      std::string user;     // empty if unknown; cleaned (cleanName())
      std::string address;  // the remote user's address
      // The server didn't check the name: RA2 in password-only mode takes
      // any name the client sends. Such a name is shown, marked, but
      // never groups connections, approvals, grace or cool-downs, and
      // doesn't count for RequireNamedUsers. (Unset means checked, or no
      // name at all.)
      bool unverified;
      // The login itself only lets the user watch (a read-only
      // password): the connection never gets control, so control is never
      // offered, granted or announced for it.
      bool viewOnly;
    };

    // A remote user's name made safe to show and log: no control
    // characters (line breaks that could forge log lines), no bidi or
    // zero-width characters that could make it read as something else,
    // invalid UTF-8 replaced, at most 64 characters
    std::string cleanName(const std::string& name);
    // The name as shown: with "(unverified)" when it wasn't checked;
    // empty if there is none
    std::string label(const Identity& who);

    struct Action {
      enum Kind {
        Accept,          // let a held connection in, with control
        AcceptViewOnly,  // let a held connection in, view-only
        Reject,          // refuse a held connection
        GrantControl,    // a connected view-only user gets control
        MakeViewOnly,    // a connected user loses control
        Disconnect       // end a connection
      };
      Kind kind;
      uint64_t id;
      std::string reason;  // for Reject and Disconnect, shown remotely
    };

    // One prompt for the local user; several connections of the same
    // user share one
    struct Prompt {
      uint64_t id;          // answer() with this
      Identity who;
      int connections;
      bool require;         // offer the approval period drop-down
      bool expiring;        // asking again before an approval ends
      int secondsLeft;
      bool paused;          // the countdown stands still (see held too)
      bool held;            // the user is choosing: the agent said so lately
    };

    class Controller {
    public:
      Controller();

      // The administrator's settings, and a stricter mode the local
      // user picked for their session (never less strict, HV-APP-9)
      void setConfig(const Config& config);
      bool raiseMode(Mode mode);
      void clearRaisedMode();
      Mode effectiveMode() const;

      // The local session changed. A switch to another user (or sign-out)
      // must call newSession() first: approvals, cool-downs and the
      // raised mode belong to the session that made them (R12).
      std::vector<Action> setLocal(Local local, uint64_t now);
      void newSession();

      // Whether the local user's notifications (the agent's toast,
      // banner, tray and prompts) are on the screen (D47). While they
      // aren't, nobody would know about a remote user: new connections
      // wait (and are refused after the prompt time), connected users
      // lose control until the notifications are back, and countdowns
      // stop. Up from the start.
      std::vector<Action> setIndicator(bool up, uint64_t now);
      bool indicatorUp() const { return indicator; }

      // A connection has authenticated. The first action is about this
      // connection (Accept, AcceptViewOnly or Reject), unless it is
      // held until the local user answers.
      std::vector<Action> connected(uint64_t id, const Identity& who,
                                    uint64_t now);
      // The connection is gone, whoever ended it. If it had control and
      // dropped on its own, the same user may come back to it for a
      // while (R8).
      void disconnected(uint64_t id, uint64_t now);
      // The local user is ending the connection: no way back to control
      // without asking, and a cool-down as after a refusal. The server
      // still calls disconnected() once it has closed.
      void localDisconnect(uint64_t id, uint64_t now);

      // The local user's answer to a prompt. periodMinutes is the chosen
      // approval period (Require); 0 means the default.
      std::vector<Action> answer(uint64_t promptId, bool approve,
                                 int periodMinutes, uint64_t now);

      // Lets a view-only user who wasn't approved in time have control
      // after all (from the tray, R10)
      std::vector<Action> approveWaiting(uint64_t id, int periodMinutes,
                                         uint64_t now);

      // The local user, from the tray's connections list: control for a
      // connected user (as if approved), or view-only (control taken
      // away, an approval ended, until given again)
      std::vector<Action> localGrant(uint64_t id, uint64_t now);
      std::vector<Action> localViewOnly(uint64_t id, uint64_t now);
      // Whether a connection has control (false if unknown)
      bool hasControl(uint64_t id) const;

      // A connection the local user asked for, to a listening viewer:
      // control at once, in any mode (it is the local user's own doing),
      // but it waits while the notifications are down like any other
      std::vector<Action> connectedOut(uint64_t id, const Identity& who,
                                       uint64_t now);

      // Time passes: timers, approval ends
      std::vector<Action> tick(uint64_t now);
      // When tick() next needs to run, or 0 if nothing is waiting
      uint64_t nextDeadline() const;

      // The names in prompts() and waiting() are label()s, for showing
      // The local user is working in the prompt (an open list, a custom
      // period): its countdown waits. The hold lasts HoldMs, so the agent
      // says it again every second; one that stops saying it, or dies, lets
      // the countdown go on. Not for a prompt about an approval running out.
      void holdPrompt(uint64_t promptId, uint64_t now);

      std::vector<Prompt> prompts(uint64_t now) const;
      // View-only users who weren't approved and could be (R10)
      std::vector<std::pair<uint64_t, Identity>> waiting() const;

      // What happened, for the audit log (HV-APP-13), oldest first
      std::vector<std::string> takeAudit();

    private:
      enum class State { Held, ViewOnly, Control, Gone };

      struct Conn {
        Identity who;
        State state;
        uint64_t prompt = 0;          // the prompt it waits on, or 0
        uint64_t approvedUntil = 0;   // Require: end of the approval
        bool waiting = false;         // view-only, not approved in time
        bool heldForIndicator = false; // waiting for the indicator...
        uint64_t heldSince = 0;        // ...since then
        bool lostControl = false;     // view-only while it's down
        bool outgoing = false;        // to a listening viewer
        // Require, view-only because nobody could be asked (locked or
        // signed out): asked about on unlock, and gone if not approved
        // then (D86)
        bool askOnUnlock = false;
      };

      struct PromptState {
        Identity who;
        std::string key;              // empty: this one connection only
        bool require;
        bool expiring;
        uint64_t deadline;            // when running
        int64_t remaining;            // when paused
        bool paused;
        uint64_t heldUntil = 0;       // the user is choosing, until then
        bool afterUnlock = false;     // for askOnUnlock connections: no
                                      // answer in time disconnects
        std::vector<uint64_t> conns;
      };

      static std::string userKey(const Identity& who);
      static std::string cooldownKey(const Identity& who);
      std::string describe(uint64_t id) const;
      std::string describe(const Identity& who) const;
      bool promptVisible() const;
      void audit(const std::string& text);
      void startCooldown(const Identity& who, uint64_t now);
      void leavePrompt(uint64_t id);

      uint64_t newPrompt(uint64_t conn, const Identity& who, bool require,
                         bool expiring, uint64_t now);
      void endPrompt(uint64_t prompt);
      void grant(uint64_t id, int periodMinutes, uint64_t now,
                 std::vector<Action>* actions);
      void refuse(uint64_t id, const std::string& reason, uint64_t now,
                  std::vector<Action>* actions);
      void notApproved(uint64_t id, const std::string& reason,
                       std::vector<Action>* actions);
      void pausePrompts(uint64_t now);
      void resumePrompts(uint64_t now);

      Config config;
      Mode raised;
      bool haveRaised;
      Local local;
      bool indicator;
      uint64_t nextPromptId;
      std::map<uint64_t, Conn> conns;
      std::map<uint64_t, PromptState> promptStates;
      // Same-user approvals and reconnect grace, by userKey()
      struct Grace {
        uint64_t until;
        Mode mode;                    // the mode control was had under
      };
      std::map<std::string, uint64_t> approvals;
      std::map<std::string, Grace> grace;
      // Refusal cool-downs, by cooldownKey()
      std::map<std::string, uint64_t> cooldowns;
      std::vector<std::string> auditLog;
    };

    // Limits from the requirements
    const int HoldMs = 3000;
    const int MaxPending = 5;
    const int ReconnectGraceSeconds = 60;
    const int UnnamedCooldownCapSeconds = 60;
    const int ExpiryWarningSeconds = 120;
    const int MaxApprovalMinutes = 24 * 60;

  };
};

#endif
