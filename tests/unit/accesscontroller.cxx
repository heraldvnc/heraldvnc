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

#include <gtest/gtest.h>

#include <herald/AccessController.h>

using namespace herald::access;

static const Identity alice = {"alice", "192.0.2.1", false, false};
static const Identity bob = {"bob", "192.0.2.2", false, false};
static const Identity nobody1 = {"", "198.51.100.7", false, false};

static Controller make(Mode mode)
{
  Controller c;
  Config cfg;
  cfg.mode = mode;
  c.setConfig(cfg);
  return c;
}

static bool has(const std::vector<Action>& actions, Action::Kind kind,
                uint64_t id)
{
  for (const Action& a : actions) {
    if (a.kind == kind && a.id == id)
      return true;
  }
  return false;
}

static const uint64_t S = 1000;  // a second

TEST(AccessController, modeNames)
{
  Mode m;
  for (int i = 0; i < 5; i++) {
    ASSERT_TRUE(parseMode(modeName((Mode)i), &m));
    EXPECT_EQ((int)m, i);
  }
  EXPECT_FALSE(parseMode("Anything", &m));
  EXPECT_FALSE(parseMode("", &m));
  EXPECT_FALSE(parseMode("Require", &m));

  // Case and surrounding spaces don't change what was meant
  ASSERT_TRUE(parseMode("requirereject", &m));
  EXPECT_EQ(m, Mode::RequireReject);
  ASSERT_TRUE(parseMode(" NOTIFYONLY\t", &m));
  EXPECT_EQ(m, Mode::NotifyOnly);
}

TEST(AccessController, notifyOnlyAndUnattendedAccept)
{
  for (Mode mode : {Mode::Unattended, Mode::NotifyOnly}) {
    Controller c = make(mode);
    EXPECT_TRUE(has(c.connected(1, nobody1, 0), Action::Accept, 1));
    EXPECT_TRUE(c.prompts(0).empty());
  }
}

TEST(AccessController, allowUnlessRefusedTimer)
{
  Controller c = make(Mode::AllowUnlessRefused);
  EXPECT_TRUE(has(c.connected(1, alice, 0), Action::AcceptViewOnly, 1));
  ASSERT_EQ(c.prompts(0).size(), 1u);
  EXPECT_EQ(c.prompts(0)[0].secondsLeft, 10);
  EXPECT_FALSE(c.prompts(0)[0].require);
  EXPECT_EQ(c.nextDeadline(), 10 * S);

  EXPECT_TRUE(c.tick(9 * S).empty());
  EXPECT_TRUE(has(c.tick(10 * S), Action::GrantControl, 1));
  EXPECT_TRUE(c.prompts(10 * S).empty());
}

TEST(AccessController, allowUnlessRefusedApproveAndRefuse)
{
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, alice, 0);
  uint64_t p = c.prompts(0)[0].id;
  EXPECT_TRUE(has(c.answer(p, true, 0, 2 * S), Action::GrantControl, 1));

  c.connected(2, bob, 3 * S);
  p = c.prompts(3 * S)[0].id;
  EXPECT_TRUE(has(c.answer(p, false, 0, 4 * S), Action::Disconnect, 2));
  // Answering twice does nothing
  EXPECT_TRUE(c.answer(p, true, 0, 4 * S).empty());
}

TEST(AccessController, cooldown)
{
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, bob, 0);
  c.answer(c.prompts(0)[0].id, false, 0, 1 * S);
  c.disconnected(1, 1 * S);

  std::vector<Action> a = c.connected(2, bob, 5 * S);
  ASSERT_TRUE(has(a, Action::Reject, 2));
  EXPECT_NE(a[0].reason.find("6 seconds"), std::string::npos);
  c.disconnected(2, 5 * S);
  // The attempt didn't extend it: 10 s after the refusal it's over
  EXPECT_TRUE(has(c.connected(3, bob, 11 * S), Action::AcceptViewOnly, 3));
  // Someone else was never affected
  EXPECT_TRUE(has(c.connected(4, alice, 6 * S), Action::AcceptViewOnly, 4));
}

TEST(AccessController, unnamedCooldownIsCapped)
{
  Controller c;
  Config cfg;
  cfg.mode = Mode::AllowUnlessRefused;
  cfg.cooldownSeconds = 600;
  c.setConfig(cfg);

  c.connected(1, nobody1, 0);
  c.answer(c.prompts(0)[0].id, false, 0, 0);
  c.disconnected(1, 0);
  EXPECT_TRUE(has(c.connected(2, nobody1, 59 * S), Action::Reject, 2));
  c.disconnected(2, 59 * S);
  EXPECT_TRUE(has(c.connected(3, nobody1, 60 * S), Action::AcceptViewOnly,
                  3));

  // A named user gets the full cool-down
  c.connected(4, bob, 0);
  c.answer(c.prompts(0).back().id, false, 0, 0);
  c.disconnected(4, 0);
  EXPECT_TRUE(has(c.connected(5, bob, 599 * S), Action::Reject, 5));
}

TEST(AccessController, requireViewOnly)
{
  Controller c = make(Mode::RequireViewOnly);
  EXPECT_TRUE(has(c.connected(1, alice, 0), Action::AcceptViewOnly, 1));
  ASSERT_EQ(c.prompts(0).size(), 1u);
  EXPECT_TRUE(c.prompts(0)[0].require);
  EXPECT_EQ(c.prompts(0)[0].secondsLeft, 30);

  // Silence: stays view-only, and can be approved later from the tray
  std::vector<Action> a = c.tick(30 * S);
  EXPECT_FALSE(has(a, Action::GrantControl, 1));
  EXPECT_FALSE(has(a, Action::Disconnect, 1));
  ASSERT_EQ(c.waiting().size(), 1u);
  EXPECT_TRUE(has(c.approveWaiting(1, 15, 40 * S), Action::GrantControl, 1));
  EXPECT_TRUE(c.waiting().empty());
}

TEST(AccessController, requireRejectHoldsTheConnection)
{
  Controller c = make(Mode::RequireReject);
  EXPECT_TRUE(c.connected(1, alice, 0).empty());
  uint64_t p = c.prompts(0)[0].id;
  EXPECT_TRUE(has(c.answer(p, true, 60, 5 * S), Action::Accept, 1));

  EXPECT_TRUE(c.connected(2, bob, 0).empty());
  EXPECT_TRUE(has(c.tick(30 * S), Action::Reject, 2));
}

TEST(AccessController, approvalCoversTheSameUser)
{
  Controller c = make(Mode::RequireReject);
  c.connected(1, alice, 0);
  // A second connection while the first waits: one answer for both
  EXPECT_TRUE(c.connected(2, alice, 1 * S).empty());
  ASSERT_EQ(c.prompts(1 * S).size(), 1u);
  EXPECT_EQ(c.prompts(1 * S)[0].connections, 2);
  std::vector<Action> a = c.answer(c.prompts(1 * S)[0].id, true, 60, 2 * S);
  EXPECT_TRUE(has(a, Action::Accept, 1));
  EXPECT_TRUE(has(a, Action::Accept, 2));

  // And while the approval runs, no new question
  EXPECT_TRUE(has(c.connected(3, alice, 10 * S), Action::Accept, 3));
  // Others are asked on their own
  EXPECT_TRUE(c.connected(4, bob, 10 * S).empty());
  EXPECT_EQ(c.prompts(10 * S).size(), 1u);
}

TEST(AccessController, unnamedUsersAreNeverGrouped)
{
  Controller c = make(Mode::RequireReject);
  c.connected(1, nobody1, 0);
  c.connected(2, nobody1, 0);
  EXPECT_EQ(c.prompts(0).size(), 2u);
  c.answer(c.prompts(0)[0].id, true, 60, 0);
  // The approval was for that connection only
  EXPECT_TRUE(c.connected(3, nobody1, 1 * S).empty());
}

TEST(AccessController, approvalExpiry)
{
  Controller c = make(Mode::RequireViewOnly);
  c.connected(1, alice, 0);
  c.answer(c.prompts(0)[0].id, true, 15, 0);

  // Asked again two minutes before the end
  EXPECT_TRUE(c.tick(12 * 60 * S).empty());
  EXPECT_TRUE(c.prompts(12 * 60 * S).empty());
  c.tick(13 * 60 * S);
  ASSERT_EQ(c.prompts(13 * 60 * S).size(), 1u);
  EXPECT_TRUE(c.prompts(13 * 60 * S)[0].expiring);
  EXPECT_EQ(c.prompts(13 * 60 * S)[0].secondsLeft, 120);

  // Unanswered: view-only at the end
  EXPECT_TRUE(has(c.tick(15 * 60 * S), Action::MakeViewOnly, 1));
}

TEST(AccessController, approvalRenewed)
{
  Controller c = make(Mode::RequireReject);
  c.connected(1, alice, 0);
  c.answer(c.prompts(0)[0].id, true, 15, 0);
  c.tick(13 * 60 * S);
  c.answer(c.prompts(13 * 60 * S)[0].id, true, 60, 14 * 60 * S);
  EXPECT_TRUE(c.tick(15 * 60 * S).empty());
  EXPECT_TRUE(c.tick(70 * 60 * S).empty());
  // Reject mode: the end of the renewed approval disconnects
  c.tick(72 * 60 * S);
  EXPECT_TRUE(has(c.tick(74 * 60 * S), Action::Disconnect, 1));
}

TEST(AccessController, pendingLimit)
{
  Controller c = make(Mode::RequireReject);
  for (int i = 1; i <= MaxPending; i++)
    EXPECT_TRUE(c.connected(i, {"", "192.0.2." + std::to_string(i), false, false},
                            0).empty());
  EXPECT_TRUE(has(c.connected(99, {"", "192.0.2.99", false, false}, 0), Action::Reject,
                  99));
}

TEST(AccessController, nobodySignedInOrLocked)
{
  for (Local l : {Local::Locked, Local::NobodySignedIn}) {
    Controller allow = make(Mode::AllowUnlessRefused);
    allow.setLocal(l, 0);
    // Allow prompts on the lock screen, and the timer lets them in
    EXPECT_TRUE(has(allow.connected(1, alice, 0), Action::AcceptViewOnly, 1));
    EXPECT_TRUE(has(allow.tick(10 * S), Action::GrantControl, 1));

    // Require, either kind: view-only, no prompt until someone is back
    // (D86)
    for (Mode mode : {Mode::RequireViewOnly, Mode::RequireReject}) {
      Controller c = make(mode);
      c.setLocal(l, 0);
      EXPECT_TRUE(has(c.connected(1, alice, 0), Action::AcceptViewOnly, 1));
      EXPECT_TRUE(c.prompts(0).empty());
      // However long nobody is there
      EXPECT_TRUE(c.tick(600 * S).empty());
      c.setLocal(Local::Active, 600 * S);
      ASSERT_EQ(c.prompts(600 * S).size(), 1u);
      EXPECT_TRUE(has(c.answer(c.prompts(600 * S)[0].id, true, 0, 601 * S),
                      Action::GrantControl, 1));
    }
  }
}

TEST(AccessController, unansweredAfterUnlockDisconnects)
{
  for (Mode mode : {Mode::RequireViewOnly, Mode::RequireReject}) {
    Controller c = make(mode);
    c.setLocal(Local::Locked, 0);
    c.connected(1, alice, 0);
    c.setLocal(Local::Active, 5 * S);
    EXPECT_TRUE(c.tick(34 * S).empty());
    EXPECT_TRUE(has(c.tick(35 * S), Action::Disconnect, 1));
    EXPECT_TRUE(c.prompts(35 * S).empty());
    // Not a refusal: no cool-down
    EXPECT_FALSE(has(c.connected(2, alice, 36 * S), Action::Reject, 2));
  }
}

TEST(AccessController, refusedAfterUnlockDisconnects)
{
  Controller c = make(Mode::RequireViewOnly);
  c.setLocal(Local::NobodySignedIn, 0);
  c.connected(1, alice, 0);
  c.setLocal(Local::Active, 5 * S);
  ASSERT_EQ(c.prompts(5 * S).size(), 1u);
  EXPECT_TRUE(has(c.answer(c.prompts(5 * S)[0].id, false, 0, 6 * S),
                  Action::Disconnect, 1));
  // A refusal starts the cool-down
  EXPECT_TRUE(has(c.connected(2, alice, 7 * S), Action::Reject, 2));
}

TEST(AccessController, lockingTurnsRequirePromptsIntoViewOnly)
{
  // A connection held for an answer is let in to watch the lock screen
  Controller reject = make(Mode::RequireReject);
  reject.connected(1, alice, 0);
  EXPECT_TRUE(has(reject.setLocal(Local::Locked, 5 * S),
                  Action::AcceptViewOnly, 1));
  EXPECT_TRUE(reject.prompts(5 * S).empty());
  EXPECT_FALSE(reject.hasControl(1));

  Controller view = make(Mode::RequireViewOnly);
  view.connected(1, alice, 0);
  EXPECT_TRUE(view.setLocal(Local::Locked, 5 * S).empty());
  EXPECT_TRUE(view.prompts(5 * S).empty());

  // Asked again on unlock, with a full countdown, and unanswered ends it
  for (Controller* c : {&reject, &view}) {
    c->setLocal(Local::Active, 100 * S);
    ASSERT_EQ(c->prompts(100 * S).size(), 1u);
    EXPECT_EQ(c->prompts(100 * S)[0].secondsLeft, 30);
    EXPECT_TRUE(has(c->tick(130 * S), Action::Disconnect, 1));
  }
}

TEST(AccessController, relockingWaitsAgain)
{
  Controller c = make(Mode::RequireReject);
  c.setLocal(Local::Locked, 0);
  c.connected(1, alice, 0);
  c.setLocal(Local::Active, 5 * S);
  c.setLocal(Local::Locked, 10 * S);
  EXPECT_TRUE(c.prompts(10 * S).empty());
  EXPECT_TRUE(c.tick(100 * S).empty());
  c.setLocal(Local::Active, 100 * S);
  ASSERT_EQ(c.prompts(100 * S).size(), 1u);
  EXPECT_TRUE(has(c.tick(130 * S), Action::Disconnect, 1));
}

TEST(AccessController, sameUserAfterUnlockSharesOnePrompt)
{
  Controller c = make(Mode::RequireViewOnly);
  c.setLocal(Local::Locked, 0);
  c.connected(1, alice, 0);
  c.connected(2, alice, 1 * S);
  c.connected(3, bob, 2 * S);
  c.setLocal(Local::Active, 5 * S);
  ASSERT_EQ(c.prompts(5 * S).size(), 2u);
  std::vector<Action> a = c.tick(35 * S);
  EXPECT_TRUE(has(a, Action::Disconnect, 1));
  EXPECT_TRUE(has(a, Action::Disconnect, 2));
  EXPECT_TRUE(has(a, Action::Disconnect, 3));
}

TEST(AccessController, anOrdinaryRequireTimeoutStaysViewOnly)
{
  // Only the wait for an unlock ends in a disconnect; a prompt that ran
  // out while someone was there leaves the user view-only, as before
  Controller c = make(Mode::RequireViewOnly);
  c.connected(1, alice, 0);
  EXPECT_FALSE(has(c.tick(30 * S), Action::Disconnect, 1));
  EXPECT_FALSE(c.hasControl(1));
  ASSERT_EQ(c.waiting().size(), 1u);
}

TEST(AccessController, secureDesktopPausesTheTimer)
{
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, alice, 0);
  c.setLocal(Local::SecureDesktop, 4 * S);
  EXPECT_TRUE(c.prompts(4 * S)[0].paused);
  EXPECT_EQ(c.nextDeadline(), 0u);
  // A UAC prompt for a minute: nothing happens
  EXPECT_TRUE(c.tick(64 * S).empty());
  c.setLocal(Local::Active, 64 * S);
  EXPECT_EQ(c.prompts(64 * S)[0].secondsLeft, 6);
  EXPECT_TRUE(c.tick(69 * S).empty());
  EXPECT_TRUE(has(c.tick(70 * S), Action::GrantControl, 1));
}

TEST(AccessController, reconnectGrace)
{
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, alice, 0);
  c.tick(10 * S);
  c.disconnected(1, 20 * S);
  EXPECT_TRUE(has(c.connected(2, alice, 50 * S), Action::Accept, 2));
  c.disconnected(2, 60 * S);
  // Too late, and never for unnamed users
  EXPECT_TRUE(has(c.connected(3, alice, 121 * S), Action::AcceptViewOnly, 3));
  c.connected(4, nobody1, 0);
  c.tick(10 * S);
  c.disconnected(4, 11 * S);
  EXPECT_TRUE(has(c.connected(5, nobody1, 12 * S), Action::AcceptViewOnly, 5));
}

TEST(AccessController, noGraceAfterLocalDisconnect)
{
  // The local user's Disconnect must stick
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, alice, 0);
  c.tick(10 * S);
  c.localDisconnect(1, 20 * S);
  c.disconnected(1, 20 * S);
  // A cool-down first, as after a refusal
  EXPECT_TRUE(has(c.connected(2, alice, 21 * S), Action::Reject, 2));
  c.disconnected(2, 21 * S);
  // Then asked again like anyone new, though within the grace minute
  EXPECT_TRUE(has(c.connected(3, alice, 31 * S), Action::AcceptViewOnly, 3));
  EXPECT_EQ(c.prompts(31 * S).size(), 1u);
}

TEST(AccessController, localDisconnectOfAWaitingConnection)
{
  // Disconnected while its prompt runs: the timer must not give the
  // connection (or the same id, if it came back) control
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, alice, 0);
  c.localDisconnect(1, 1 * S);
  EXPECT_TRUE(c.prompts(1 * S).empty());
  EXPECT_TRUE(c.tick(10 * S).empty());
  c.disconnected(1, 11 * S);
  EXPECT_TRUE(c.waiting().empty());
}

TEST(AccessController, noGraceIntoAStricterMode)
{
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, alice, 0);
  c.tick(10 * S);
  c.disconnected(1, 20 * S);
  ASSERT_TRUE(c.raiseMode(Mode::RequireViewOnly));
  EXPECT_TRUE(has(c.connected(2, alice, 30 * S), Action::AcceptViewOnly, 2));
  EXPECT_TRUE(c.prompts(30 * S)[0].require);
}

TEST(AccessController, noGraceUnderRequire)
{
  // Under Require only a running approval gives control: grace used to
  // give it with no end at all
  Controller c = make(Mode::RequireViewOnly);
  c.connected(1, alice, 0);
  c.answer(c.prompts(0)[0].id, true, 1, 1 * S);
  c.disconnected(1, 50 * S);
  // Still approved: control
  EXPECT_TRUE(has(c.connected(2, alice, 55 * S), Action::Accept, 2));
  c.disconnected(2, 56 * S);
  // The approval ended at 61 s, the grace would have run to 116 s
  EXPECT_TRUE(has(c.connected(3, alice, 70 * S), Action::AcceptViewOnly, 3));
}

TEST(AccessController, disconnectedLeavesNothingBehind)
{
  // What a connection leaves must not act on later ones
  Controller c = make(Mode::RequireViewOnly);
  c.connected(1, alice, 0);
  c.tick(30 * S);
  ASSERT_EQ(c.waiting().size(), 1u);
  c.disconnected(1, 31 * S);
  EXPECT_TRUE(c.waiting().empty());

  c.connected(2, bob, 40 * S);
  c.disconnected(2, 41 * S);
  EXPECT_TRUE(c.prompts(41 * S).empty());
  EXPECT_EQ(c.nextDeadline(), 0u);
  // A new connection of the same user gets its own prompt
  c.connected(3, bob, 42 * S);
  std::vector<Prompt> p = c.prompts(42 * S);
  ASSERT_EQ(p.size(), 1u);
  EXPECT_EQ(p[0].connections, 1);
}

TEST(AccessController, requireUserName)
{
  Controller c;
  Config cfg;
  cfg.mode = Mode::NotifyOnly;
  cfg.requireUserName = true;
  c.setConfig(cfg);
  EXPECT_TRUE(has(c.connected(1, nobody1, 0), Action::Reject, 1));
  EXPECT_TRUE(has(c.connected(2, alice, 0), Action::Accept, 2));
}

TEST(AccessController, raiseOnlyUpwards)
{
  Controller c = make(Mode::AllowUnlessRefused);
  EXPECT_FALSE(c.raiseMode(Mode::NotifyOnly));
  EXPECT_EQ(c.effectiveMode(), Mode::AllowUnlessRefused);
  EXPECT_TRUE(c.raiseMode(Mode::RequireReject));
  EXPECT_EQ(c.effectiveMode(), Mode::RequireReject);
  EXPECT_TRUE(c.connected(1, alice, 0).empty());
  // Ends with the session
  c.newSession();
  EXPECT_EQ(c.effectiveMode(), Mode::AllowUnlessRefused);
}

TEST(AccessController, newSessionForgetsApprovals)
{
  Controller c = make(Mode::RequireReject);
  c.connected(1, alice, 0);
  c.answer(c.prompts(0)[0].id, true, 60, 0);
  c.disconnected(1, 1 * S);
  c.newSession();
  // Another user's session: alice must be approved again
  EXPECT_TRUE(c.connected(2, alice, 2 * S).empty());
}

TEST(AccessController, audit)
{
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, nobody1, 0);
  c.answer(c.prompts(0)[0].id, false, 0, 0);
  std::vector<std::string> log = c.takeAudit();
  ASSERT_EQ(log.size(), 2u);
  EXPECT_NE(log[0].find("Unknown Remote User at 198.51.100.7"),
            std::string::npos);
  EXPECT_NE(log[1].find("refused"), std::string::npos);
  EXPECT_TRUE(c.takeAudit().empty());
}

// D47: while the notifications aren't on the screen, nobody gets in or
// keeps control unseen

TEST(AccessController, indicatorDownHoldsNewConnections)
{
  Controller c = make(Mode::NotifyOnly);
  EXPECT_TRUE(c.setIndicator(false, 0).empty());
  EXPECT_FALSE(c.indicatorUp());

  // Held: no answer either way yet
  EXPECT_TRUE(c.connected(1, alice, 1 * S).empty());

  // Back: let in as the mode says
  EXPECT_TRUE(has(c.setIndicator(true, 2 * S), Action::Accept, 1));
}

TEST(AccessController, indicatorDownRefusesAfterThePromptTime)
{
  Controller c = make(Mode::NotifyOnly);
  c.setIndicator(false, 0);
  c.connected(1, alice, 0);
  EXPECT_FALSE(has(c.tick(29 * S), Action::Reject, 1));
  EXPECT_EQ(c.nextDeadline(), 30 * S);
  EXPECT_TRUE(has(c.tick(30 * S), Action::Reject, 1));
  // And it's gone for good
  EXPECT_FALSE(has(c.setIndicator(true, 31 * S), Action::Accept, 1));
}

TEST(AccessController, indicatorDownTakesControlUntilBack)
{
  Controller c = make(Mode::NotifyOnly);
  EXPECT_TRUE(has(c.connected(1, alice, 0), Action::Accept, 1));
  EXPECT_TRUE(has(c.setIndicator(false, 1 * S), Action::MakeViewOnly, 1));
  EXPECT_TRUE(has(c.setIndicator(true, 2 * S), Action::GrantControl, 1));
}

TEST(AccessController, indicatorDownStopsTheTimer)
{
  Controller c = make(Mode::AllowUnlessRefused);
  EXPECT_TRUE(has(c.connected(1, alice, 0), Action::AcceptViewOnly, 1));
  c.setIndicator(false, 4 * S);
  // The 10 s timer would have run out, but nobody could see it
  EXPECT_FALSE(has(c.tick(20 * S), Action::GrantControl, 1));
  ASSERT_EQ(c.prompts(20 * S).size(), 1u);
  EXPECT_TRUE(c.prompts(20 * S)[0].paused);
  // Back: the 6 s left run from now
  c.setIndicator(true, 20 * S);
  EXPECT_FALSE(has(c.tick(25 * S), Action::GrantControl, 1));
  EXPECT_TRUE(has(c.tick(26 * S), Action::GrantControl, 1));
}

TEST(AccessController, indicatorBackKeepsAnEndedApprovalEnded)
{
  Controller c = make(Mode::RequireViewOnly);
  c.connected(1, alice, 0);
  ASSERT_EQ(c.prompts(0).size(), 1u);
  c.answer(c.prompts(0)[0].id, true, 1, 0);  // one minute
  EXPECT_TRUE(has(c.setIndicator(false, 10 * S), Action::MakeViewOnly, 1));
  // The approval runs out while the notifications are gone
  c.tick(61 * S);
  EXPECT_FALSE(has(c.setIndicator(true, 62 * S), Action::GrantControl, 1));
}

// Remote user names: safe to show, and only checked ones identify anyone

TEST(AccessController, cleanNameKeepsOrdinaryNames)
{
  EXPECT_EQ(cleanName("alice"), "alice");
  EXPECT_EQ(cleanName("Jos\xc3\xa9 \xe6\x9d\x8e"), "Jos\xc3\xa9 \xe6\x9d\x8e");
  EXPECT_EQ(cleanName("  bob  "), "bob");
  EXPECT_EQ(cleanName(""), "");
}

TEST(AccessController, cleanNameDropsWhatCouldMislead)
{
  // Line breaks (forged log lines), tabs, escape sequences
  EXPECT_EQ(cleanName("eve\r\nAccess: approved"), "eveAccess: approved");
  EXPECT_EQ(cleanName("a\tb\x1b[31mc\x7f"), "ab[31mc");
  // C1 controls
  EXPECT_EQ(cleanName("x\xc2\x85y"), "xy");
  // Bidi override (U+202E) that would show "exe.txt" as "txt.exe"
  EXPECT_EQ(cleanName("IT \xe2\x80\xae" "exe.txt"), "IT exe.txt");
  // Zero-width space, isolates, byte order mark
  EXPECT_EQ(cleanName("ad\xe2\x80\x8bmin\xe2\x81\xa6\xef\xbb\xbf"), "admin");
}

TEST(AccessController, cleanNameReplacesBadUtf8)
{
  EXPECT_EQ(cleanName("a\xffz"), "a\xef\xbf\xbdz");
  // Overlong encoding of '/'
  EXPECT_EQ(cleanName("\xc0\xaf"), "\xef\xbf\xbd\xef\xbf\xbd");
  // Cut short at the end
  EXPECT_EQ(cleanName("ok\xe2\x82"), "ok\xef\xbf\xbd\xef\xbf\xbd");
}

TEST(AccessController, cleanNameIsShort)
{
  std::string longName(300, 'n');
  std::string out = cleanName(longName);
  EXPECT_EQ(out, std::string(64, 'n') + "\xe2\x80\xa6");
}

TEST(AccessController, labelMarksUncheckedNames)
{
  EXPECT_EQ(label({"alice", "192.0.2.1", false, false}), "alice");
  EXPECT_EQ(label({"alice", "192.0.2.1", true, false}), "alice (unverified)");
  EXPECT_EQ(label({"", "192.0.2.1", true, false}), "");
}

TEST(AccessController, uncheckedNamesDontJoinPrompts)
{
  // Same claimed name and address: still two separate questions
  const Identity claimed = {"alice", "192.0.2.1", true, false};
  Controller c = make(Mode::RequireViewOnly);
  c.connected(1, claimed, 0);
  c.connected(2, claimed, 0);
  std::vector<Prompt> p = c.prompts(0);
  ASSERT_EQ(p.size(), 2u);
  EXPECT_EQ(p[0].who.user, "alice (unverified)");
}

TEST(AccessController, uncheckedNamesDontInheritApprovals)
{
  Controller c = make(Mode::RequireViewOnly);
  c.connected(1, alice, 0);
  c.answer(c.prompts(0)[0].id, true, 30, 0);
  // Someone else with the password claims to be alice, from her address
  const Identity claimed = {"alice", "192.0.2.1", true, false};
  EXPECT_FALSE(has(c.connected(2, claimed, 1 * S), Action::Accept, 2));
}

TEST(AccessController, uncheckedNamesDontSatisfyRequireNamedUsers)
{
  Controller c;
  Config cfg;
  cfg.mode = Mode::NotifyOnly;
  cfg.requireUserName = true;
  c.setConfig(cfg);
  EXPECT_TRUE(has(c.connected(1, {"alice", "192.0.2.1", true, false}, 0),
                  Action::Reject, 1));
  EXPECT_TRUE(has(c.connected(2, alice, 0), Action::Accept, 2));
}

TEST(AccessController, uncheckedNamesShareTheAddressCooldown)
{
  // A refused client can't dodge the cool-down with a new name
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, {"one", "192.0.2.9", true, false}, 0);
  c.answer(c.prompts(0)[0].id, false, 0, 0);
  EXPECT_TRUE(has(c.connected(2, {"two", "192.0.2.9", true, false}, 1 * S),
                  Action::Reject, 2));
}

// The tray's connections list goes through the rules too

TEST(AccessController, localViewOnlyTakesControlAndApproval)
{
  Controller c = make(Mode::RequireViewOnly);
  c.connected(1, alice, 0);
  c.answer(c.prompts(0)[0].id, true, 30, 0);
  EXPECT_TRUE(c.hasControl(1));
  EXPECT_TRUE(has(c.localViewOnly(1, 1 * S), Action::MakeViewOnly, 1));
  EXPECT_FALSE(c.hasControl(1));
  // The approval went with it: alice reconnecting is asked again
  EXPECT_FALSE(has(c.connected(2, alice, 2 * S), Action::Accept, 2));
  // And the tray can give control back
  ASSERT_EQ(c.waiting().size(), 1u);
  EXPECT_TRUE(has(c.localGrant(1, 3 * S), Action::GrantControl, 1));
}

TEST(AccessController, localGrantEndsTheWait)
{
  Controller c = make(Mode::AllowUnlessRefused);
  EXPECT_TRUE(has(c.connected(1, alice, 0), Action::AcceptViewOnly, 1));
  EXPECT_TRUE(has(c.localGrant(1, 1 * S), Action::GrantControl, 1));
  EXPECT_TRUE(c.prompts(1 * S).empty());
  // Already has control: nothing to do
  EXPECT_TRUE(c.localGrant(1, 2 * S).empty());
}

TEST(AccessController, localGrantNotWhileTheNotificationsAreDown)
{
  Controller c = make(Mode::NotifyOnly);
  c.setIndicator(false, 0);
  c.connected(1, alice, 0);
  EXPECT_TRUE(c.localGrant(1, 1 * S).empty());
}

TEST(AccessController, connectedOutHasControlInAnyMode)
{
  for (Mode mode : {Mode::AllowUnlessRefused, Mode::RequireReject}) {
    Controller c = make(mode);
    EXPECT_TRUE(has(c.connectedOut(1, {"", "192.0.2.5::5500", false, false}, 0),
                    Action::Accept, 1));
    EXPECT_TRUE(c.hasControl(1));
    EXPECT_TRUE(c.prompts(0).empty());
  }
}

TEST(AccessController, connectedOutWaitsForTheNotifications)
{
  Controller c = make(Mode::NotifyOnly);
  c.setIndicator(false, 0);
  EXPECT_TRUE(c.connectedOut(1, {"", "192.0.2.5::5500", false, false}, 0).empty());
  EXPECT_TRUE(has(c.setIndicator(true, 1 * S), Action::Accept, 1));
}

// Linux: nothing asks on the lock screen, and a locked screen means
// nobody is using the computer (D86): Allow Unless Refused lets the remote
// user in at once, Require asks whoever unlocks it
static Controller makeNoLockPrompts(Mode mode)
{
  Controller c;
  Config cfg;
  cfg.mode = mode;
  cfg.promptOnLockScreen = false;
  c.setConfig(cfg);
  return c;
}

TEST(AccessController, lockedScreenAdmitsAtOnce)
{
  Controller c = makeNoLockPrompts(Mode::AllowUnlessRefused);
  c.setLocal(Local::Locked, 0);

  // Connected while locked: control at once, no question, no timer
  EXPECT_TRUE(has(c.connected(1, alice, 1 * S), Action::Accept, 1));
  EXPECT_TRUE(c.hasControl(1));
  EXPECT_TRUE(c.prompts(1 * S).empty());
  EXPECT_TRUE(c.tick(600 * S).empty());

  // Unlocked: nothing to ask, and control stays
  EXPECT_TRUE(c.setLocal(Local::Active, 700 * S).empty());
  EXPECT_TRUE(c.prompts(700 * S).empty());
  EXPECT_TRUE(c.hasControl(1));

  // A read-only login still only watches
  Controller r = makeNoLockPrompts(Mode::AllowUnlessRefused);
  r.setLocal(Local::Locked, 0);
  EXPECT_TRUE(has(r.connected(1, {"carol", "192.0.2.3", false, true}, 0),
                  Action::AcceptViewOnly, 1));
  EXPECT_FALSE(r.hasControl(1));
}

TEST(AccessController, lockingAdmitsWhoeverIsWaiting)
{
  Controller c = makeNoLockPrompts(Mode::AllowUnlessRefused);
  EXPECT_TRUE(has(c.connected(1, alice, 0), Action::AcceptViewOnly, 1));
  EXPECT_TRUE(c.tick(4 * S).empty());

  // The local user locked the screen and left: nobody is left to refuse
  EXPECT_TRUE(has(c.setLocal(Local::Locked, 4 * S), Action::GrantControl, 1));
  EXPECT_TRUE(c.hasControl(1));
  EXPECT_TRUE(c.prompts(4 * S).empty());
  EXPECT_TRUE(c.tick(100 * S).empty());

  // Unlocked, the next one is asked as usual, with the whole timer
  c.setLocal(Local::Active, 100 * S);
  EXPECT_TRUE(has(c.connected(2, bob, 100 * S), Action::AcceptViewOnly, 2));
  ASSERT_EQ(c.prompts(100 * S).size(), 1u);
  EXPECT_FALSE(c.prompts(100 * S)[0].paused);
  EXPECT_TRUE(c.tick(109 * S).empty());
  EXPECT_TRUE(has(c.tick(110 * S), Action::GrantControl, 2));
}

TEST(AccessController, lockedScreenRequireStillAsksOnUnlock)
{
  // Require is the same on Linux as on Windows (D86): view-only while
  // locked, asked about on unlock
  Controller c = makeNoLockPrompts(Mode::RequireViewOnly);
  c.setLocal(Local::Locked, 0);
  EXPECT_TRUE(has(c.connected(1, alice, 0), Action::AcceptViewOnly, 1));
  EXPECT_FALSE(c.hasControl(1));
  EXPECT_TRUE(c.prompts(0).empty());
  c.setLocal(Local::Active, 50 * S);
  ASSERT_EQ(c.prompts(50 * S).size(), 1u);
  uint64_t prompt = c.prompts(50 * S)[0].id;
  EXPECT_TRUE(has(c.answer(prompt, true, 0, 51 * S), Action::GrantControl, 1));
}

TEST(AccessController, windowsLockScreenStillLetsTheTimerRun)
{
  // The default (Windows): the server asks on the lock screen itself
  Controller c = make(Mode::AllowUnlessRefused);
  c.setLocal(Local::Locked, 0);
  c.connected(1, alice, 0);
  EXPECT_FALSE(c.prompts(0)[0].paused);
  EXPECT_TRUE(has(c.tick(10 * S), Action::GrantControl, 1));
}

// The local user is choosing in the prompt: its countdown waits
static Controller makeRequire()
{
  Controller c;
  Config cfg;
  cfg.mode = Mode::RequireViewOnly;
  cfg.promptSeconds = 30;
  c.setConfig(cfg);
  return c;
}

TEST(AccessController, aHeldPromptWaits)
{
  Controller c = makeRequire();
  c.connected(1, alice, 0);
  uint64_t prompt = c.prompts(0)[0].id;
  EXPECT_FALSE(c.prompts(0)[0].held);

  // 10 s in, the list is opened: 20 s are left and they stay 20 s
  c.holdPrompt(prompt, 10 * S);
  EXPECT_TRUE(c.prompts(10 * S)[0].held);
  EXPECT_EQ(c.prompts(10 * S)[0].secondsLeft, 20);
  // Said again every second, for a minute: it never runs out
  for (uint64_t t = 11; t <= 70; t++) {
    c.holdPrompt(prompt, t * S);
    EXPECT_TRUE(c.tick(t * S).empty());
  }
  EXPECT_EQ(c.prompts(70 * S)[0].secondsLeft, 20);
}

TEST(AccessController, aHoldEndsWhenTheAgentStopsSayingIt)
{
  Controller c = makeRequire();
  c.connected(1, alice, 0);
  uint64_t prompt = c.prompts(0)[0].id;
  c.holdPrompt(prompt, 10 * S);

  // Nothing more: after HoldMs the countdown goes on from 20 s
  EXPECT_TRUE(c.tick(12 * S).empty());
  EXPECT_TRUE(c.prompts(12 * S)[0].held);
  EXPECT_TRUE(c.tick(13 * S).empty());
  EXPECT_FALSE(c.prompts(13 * S)[0].held);
  EXPECT_EQ(c.prompts(13 * S)[0].secondsLeft, 20);
  EXPECT_TRUE(c.tick(32 * S).empty());
  EXPECT_EQ(c.prompts(32 * S).size(), 1u);
  c.tick(33 * S);                          // not approved in time
  EXPECT_TRUE(c.prompts(33 * S).empty());
}

TEST(AccessController, theLockScreenDoesNotEndAHold)
{
  // Windows, where the prompt is still asked on the lock screen (on Linux
  // locking lets the Allow Unless Refused user in: lockingAdmitsWhoeverIsWaiting)
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, alice, 0);
  uint64_t prompt = c.prompts(0)[0].id;
  c.holdPrompt(prompt, 5 * S);
  c.setLocal(Local::Locked, 6 * S);
  c.setLocal(Local::Active, 7 * S);
  // Still held: the unlock didn't restart the countdown
  EXPECT_TRUE(c.prompts(7 * S)[0].held);
  EXPECT_TRUE(c.prompts(7 * S)[0].paused);
}

TEST(AccessController, anExpiringApprovalIsNotHeld)
{
  Controller c = makeRequire();
  c.connected(1, alice, 0);
  uint64_t prompt = c.prompts(0)[0].id;
  // An unknown prompt does nothing
  c.holdPrompt(prompt + 99, 1 * S);
  EXPECT_FALSE(c.prompts(1 * S)[0].held);
}

// A read-only login (the read-only password) can only watch: it is never
// offered, granted or announced control
static const Identity watcher = {"alice", "192.0.2.1", true, true};

static bool audited(Controller& c, const std::string& text)
{
  for (const std::string& line : c.takeAudit()) {
    if (line.find(text) != std::string::npos)
      return true;
  }
  return false;
}

TEST(AccessController, aReadOnlyLoginWatchesWithoutAQuestion)
{
  for (Mode mode : {Mode::Unattended, Mode::NotifyOnly,
                    Mode::AllowUnlessRefused, Mode::RequireViewOnly}) {
    Controller c = make(mode);
    std::vector<Action> a = c.connected(1, watcher, 0);
    EXPECT_TRUE(has(a, Action::AcceptViewOnly, 1)) << modeName(mode);
    EXPECT_FALSE(has(a, Action::Accept, 1)) << modeName(mode);
    EXPECT_TRUE(c.prompts(0).empty()) << modeName(mode);
    EXPECT_FALSE(c.hasControl(1)) << modeName(mode);
    std::vector<std::string> log = c.takeAudit();
    ASSERT_FALSE(log.empty());
    EXPECT_NE(log.back().find("connected view-only (a read-only login"),
              std::string::npos) << log.back();
    // No timer runs out into control
    EXPECT_FALSE(has(c.tick(60 * S), Action::GrantControl, 1));
    EXPECT_FALSE(c.hasControl(1));
    for (const std::string& line : c.takeAudit())
      EXPECT_EQ(line.find("control"), std::string::npos) << line;
  }
}

TEST(AccessController, aReadOnlyLoginIsNeverGivenControl)
{
  Controller c = make(Mode::AllowUnlessRefused);
  c.connected(1, watcher, 0);
  c.takeAudit();
  // Not from the tray either
  EXPECT_TRUE(c.localGrant(1, 1 * S).empty());
  EXPECT_FALSE(c.hasControl(1));
  EXPECT_FALSE(audited(c, "gave control"));
  // The notifications going away and coming back don't give it either
  c.setIndicator(false, 2 * S);
  EXPECT_FALSE(has(c.setIndicator(true, 3 * S), Action::GrantControl, 1));
  EXPECT_FALSE(c.hasControl(1));
}

TEST(AccessController, aReadOnlyLoginStillWaitsForApprovalUnderRequire)
{
  Controller c = make(Mode::RequireReject);
  // Held like anyone else: even watching needs the approval
  EXPECT_TRUE(c.connected(1, watcher, 0).empty());
  ASSERT_EQ(c.prompts(0).size(), 1u);
  std::vector<Action> a = c.answer(c.prompts(0)[0].id, true, 60, 2 * S);
  EXPECT_TRUE(has(a, Action::AcceptViewOnly, 1));
  EXPECT_FALSE(has(a, Action::Accept, 1));
  EXPECT_FALSE(c.hasControl(1));
  EXPECT_TRUE(audited(c, "approved alice (unverified) at 192.0.2.1 to watch"));

  // The approval to watch is no approval to control: the same address
  // with a full login is asked about again
  EXPECT_TRUE(c.connected(2, {"alice", "192.0.2.1", true, false}, 3 * S)
              .empty());
  EXPECT_EQ(c.prompts(3 * S).size(), 1u);

  // Refused, it goes
  Controller d = make(Mode::RequireReject);
  d.connected(1, watcher, 0);
  a = d.answer(d.prompts(0)[0].id, false, 0, 1 * S);
  EXPECT_TRUE(has(a, Action::Reject, 1) || has(a, Action::Disconnect, 1));
}
