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

#include <rfb/LatencyStats.h>

using rfb::LatencyStats;

TEST(LatencyStats, empty)
{
  LatencyStats stats;

  EXPECT_TRUE(stats.isEmpty());
  EXPECT_TRUE(stats.report().empty());
  EXPECT_EQ(stats.summary(LatencyStats::Total).count, 0u);
}

TEST(LatencyStats, summary)
{
  LatencyStats stats;
  LatencyStats::Summary s;

  // 1..100 ms, added out of order
  for (int i = 100; i >= 1; i--)
    stats.addMicros(LatencyStats::Total, i * 1000);

  s = stats.summary(LatencyStats::Total);
  EXPECT_EQ(s.count, 100u);
  EXPECT_DOUBLE_EQ(s.min, 1.0);
  EXPECT_DOUBLE_EQ(s.max, 100.0);
  EXPECT_DOUBLE_EQ(s.avg, 50.5);
  EXPECT_DOUBLE_EQ(s.p50, 50.0);
  EXPECT_DOUBLE_EQ(s.p95, 95.0);
}

TEST(LatencyStats, singleSample)
{
  LatencyStats stats;
  LatencyStats::Summary s;

  stats.addMicros(LatencyStats::Encode, 2500);

  s = stats.summary(LatencyStats::Encode);
  EXPECT_EQ(s.count, 1u);
  EXPECT_DOUBLE_EQ(s.min, 2.5);
  EXPECT_DOUBLE_EQ(s.p50, 2.5);
  EXPECT_DOUBLE_EQ(s.p95, 2.5);
  EXPECT_DOUBLE_EQ(s.max, 2.5);
}

TEST(LatencyStats, stagesAreSeparate)
{
  LatencyStats stats;

  stats.addMicros(LatencyStats::Grab, 1000);
  stats.addMicros(LatencyStats::Send, 3000);

  EXPECT_EQ(stats.summary(LatencyStats::Grab).count, 1u);
  EXPECT_EQ(stats.summary(LatencyStats::Send).count, 1u);
  EXPECT_EQ(stats.summary(LatencyStats::Encode).count, 0u);
}

TEST(LatencyStats, timePoints)
{
  LatencyStats stats;
  LatencyStats::TimePoint start;

  start = LatencyStats::now();
  stats.add(LatencyStats::Wait, start, start + std::chrono::microseconds(1500));
  // A clock going backwards counts as zero
  stats.add(LatencyStats::Wait, start, start - std::chrono::milliseconds(1));

  EXPECT_DOUBLE_EQ(stats.summary(LatencyStats::Wait).max, 1.5);
  EXPECT_DOUBLE_EQ(stats.summary(LatencyStats::Wait).min, 0.0);
}

TEST(LatencyStats, report)
{
  LatencyStats stats;
  std::vector<std::string> lines;

  stats.addMicros(LatencyStats::Total, 4000);
  stats.addMicros(LatencyStats::Grab, 1200);

  lines = stats.report();
  ASSERT_EQ(lines.size(), 2u);
  // In stage order, not in the order added
  EXPECT_EQ(lines[0], "grab: n=1 min=1.2 avg=1.2 p50=1.2 p95=1.2 max=1.2 ms");
  EXPECT_EQ(lines[1], "total: n=1 min=4.0 avg=4.0 p50=4.0 p95=4.0 max=4.0 ms");
}

TEST(LatencyStats, clear)
{
  LatencyStats stats;

  stats.addMicros(LatencyStats::Queue, 1000);
  stats.clear();

  EXPECT_TRUE(stats.isEmpty());
}

TEST(LatencyStats, bounded)
{
  LatencyStats stats;

  for (int i = 0; i < 150000; i++)
    stats.addMicros(LatencyStats::Interval, 16000);

  EXPECT_EQ(stats.summary(LatencyStats::Interval).count, 100000u);
}
