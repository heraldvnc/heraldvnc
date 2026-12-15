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

#include <vector>

#include <gtest/gtest.h>

#include <rfb/PointerQueue.h>

struct Sent {
  int x, y;
  uint16_t mask;
  bool operator==(const Sent& o) const {
    return x == o.x && y == o.y && mask == o.mask;
  }
};

static void PrintTo(const Sent& s, std::ostream* os)
{
  *os << "(" << s.x << "," << s.y << " mask " << s.mask << ")";
}

struct Recorder {
  std::vector<Sent> sent;
  rfb::PointerQueue q{[this](const core::Point& p, uint16_t m) {
    sent.push_back({p.x, p.y, m});
  }};
};

TEST(PointerQueue, firstEventGoesOutAtOnce)
{
  Recorder r;
  r.q.add({5, 6}, 0);
  EXPECT_EQ(r.sent, (std::vector<Sent>{{5, 6, 0}}));
}

TEST(PointerQueue, movesTogetherBecomeTheLatest)
{
  Recorder r;
  r.q.add({0, 0}, 0);
  for (int i = 1; i <= 50; i++)
    r.q.add({i, i * 2}, 0);
  EXPECT_EQ(r.sent.size(), 1u);
  r.q.flush();
  EXPECT_EQ(r.sent.back(), (Sent{50, 100, 0}));
  EXPECT_EQ(r.sent.size(), 2u);
  EXPECT_EQ(r.q.takeMerged(), 49u);
  EXPECT_EQ(r.q.takeMerged(), 0u);
  // Nothing left to send
  r.q.flush();
  EXPECT_EQ(r.sent.size(), 2u);
}

TEST(PointerQueue, aClickIsNeverMerged)
{
  Recorder r;
  r.q.add({0, 0}, 0);
  r.q.add({10, 10}, 0);
  r.q.add({20, 20}, 0);
  // Press at 20,20: the move there goes first, then the press, at once
  r.q.add({20, 20}, 1);
  r.q.add({30, 30}, 1);
  r.q.add({40, 40}, 1);
  r.q.add({40, 40}, 0);
  EXPECT_EQ(r.sent, (std::vector<Sent>{
    {0, 0, 0}, {20, 20, 0}, {20, 20, 1}, {40, 40, 1}, {40, 40, 0}}));
}

TEST(PointerQueue, aDragStartsWhereThePressWas)
{
  Recorder r;
  r.q.add({0, 0}, 0);
  r.q.add({100, 100}, 1);   // press
  r.q.add({150, 100}, 1);   // drag
  r.q.add({200, 100}, 1);
  r.q.flush();
  EXPECT_EQ(r.sent, (std::vector<Sent>{
    {0, 0, 0}, {100, 100, 1}, {200, 100, 1}}));
}

TEST(PointerQueue, everyWheelStepGoesOut)
{
  Recorder r;
  r.q.add({0, 0}, 0);
  for (int i = 0; i < 3; i++) {
    r.q.add({0, 0}, 8);    // wheel up: button 4 down...
    r.q.add({0, 0}, 0);    // ...and up
  }
  EXPECT_EQ(r.sent.size(), 7u);
  EXPECT_EQ(r.q.takeMerged(), 0u);
}

TEST(PointerQueue, aMoveAfterTheClickWaits)
{
  Recorder r;
  r.q.add({0, 0}, 1);
  r.q.add({0, 0}, 0);
  r.q.add({7, 7}, 0);
  EXPECT_EQ(r.sent.size(), 2u);
  r.q.flush();
  EXPECT_EQ(r.sent.back(), (Sent{7, 7, 0}));
}
