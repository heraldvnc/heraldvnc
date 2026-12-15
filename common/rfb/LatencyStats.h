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

// -=- LatencyStats.h
//
// Collects how long each stage of a framebuffer update takes, and
// summarises it as min/avg/percentiles/max for periodic logging.

#ifndef __RFB_LATENCYSTATS_H__
#define __RFB_LATENCYSTATS_H__

#include <stdint.h>

#include <chrono>
#include <string>
#include <vector>

namespace rfb {

  class LatencyStats {
  public:
    typedef std::chrono::steady_clock Clock;
    typedef Clock::time_point TimePoint;

    enum Stage {
      Wait,       // change reported -> update started by the frame clock
      Grab,       // pixels copied from the screen
      Compare,    // compared against the previous frame
      Interval,   // time between two updates
      Queue,      // per client: change reported -> encoding starts
      Encode,     // per client: encoding
      Send,       // per client: encoded -> written to the socket
      Total,      // per client: change reported -> written to the socket
      StageCount
    };

    struct Summary {
      size_t count;
      double min, avg, p50, p95, max;   // milliseconds
    };

    LatencyStats();

    static TimePoint now() { return Clock::now(); }
    static const char* stageName(Stage stage);

    void add(Stage stage, TimePoint start, TimePoint end);
    void addMicros(Stage stage, int64_t us);

    bool isEmpty() const;
    Summary summary(Stage stage) const;
    // One line per stage that has samples, e.g.
    // "total: n=120 min=1.2 avg=4.5 p50=3.9 p95=9.8 max=15.0 ms"
    std::vector<std::string> report() const;
    void clear();

  private:
    // Bounds the memory used between two reports
    static const size_t maxSamples = 100000;
    std::vector<int64_t> samples[StageCount];
  };

}

#endif
