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

#include <algorithm>

#include <core/string.h>

#include <rfb/LatencyStats.h>

using namespace rfb;

static const char* stageNames[LatencyStats::StageCount] = {
  "wait", "grab", "compare", "interval",
  "queue", "encode", "send", "total"
};

LatencyStats::LatencyStats()
{
}

const char* LatencyStats::stageName(Stage stage)
{
  return stageNames[stage];
}

void LatencyStats::add(Stage stage, TimePoint start, TimePoint end)
{
  addMicros(stage, std::chrono::duration_cast<std::chrono::microseconds>(
                     end - start).count());
}

void LatencyStats::addMicros(Stage stage, int64_t us)
{
  if (us < 0)
    us = 0;
  if (samples[stage].size() < maxSamples)
    samples[stage].push_back(us);
}

bool LatencyStats::isEmpty() const
{
  for (const std::vector<int64_t>& s : samples) {
    if (!s.empty())
      return false;
  }
  return true;
}

// Nearest-rank percentile of sorted samples
static double percentile(const std::vector<int64_t>& sorted, int pct)
{
  size_t rank;

  rank = (sorted.size() * pct + 99) / 100;
  if (rank < 1)
    rank = 1;
  return sorted[rank - 1] / 1000.0;
}

LatencyStats::Summary LatencyStats::summary(Stage stage) const
{
  Summary s = {};
  std::vector<int64_t> sorted;
  int64_t sum;

  if (samples[stage].empty())
    return s;

  sorted = samples[stage];
  std::sort(sorted.begin(), sorted.end());

  sum = 0;
  for (int64_t v : sorted)
    sum += v;

  s.count = sorted.size();
  s.min = sorted.front() / 1000.0;
  s.max = sorted.back() / 1000.0;
  s.avg = sum / 1000.0 / sorted.size();
  s.p50 = percentile(sorted, 50);
  s.p95 = percentile(sorted, 95);

  return s;
}

std::vector<std::string> LatencyStats::report() const
{
  std::vector<std::string> lines;

  for (int i = 0; i < StageCount; i++) {
    Summary s;

    if (samples[i].empty())
      continue;

    s = summary((Stage)i);
    lines.push_back(core::format("%s: n=%u min=%.1f avg=%.1f p50=%.1f "
                                 "p95=%.1f max=%.1f ms",
                                 stageNames[i], (unsigned)s.count, s.min, s.avg,
                                 s.p50, s.p95, s.max));
  }

  return lines;
}

void LatencyStats::clear()
{
  for (std::vector<int64_t>& s : samples)
    s.clear();
}
