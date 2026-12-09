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

// -=- PointerQueue.h
//
// Pointer moves that arrive together are injected as one (HV-PERF-6).
// When a client's messages pile up (a slow moment on the server, or a
// burst from the network), injecting every move in turn only replays
// where the pointer has been. A move with the same buttons as the last
// event sent waits here, and the next one replaces it, so only the
// latest position goes out. An event that changes the buttons (a click,
// a release, a wheel step) is never merged: what waits goes first, then
// the change itself at its own position. The server flushes the queue
// when the client's input runs dry and before anything that must come
// after the pointer, such as a key.

#ifndef __RFB_POINTERQUEUE_H__
#define __RFB_POINTERQUEUE_H__

#include <stdint.h>

#include <functional>

#include <core/Rect.h>

namespace rfb {

  class PointerQueue {
  public:
    typedef std::function<void(const core::Point&, uint16_t)> Sink;

    PointerQueue(Sink sink);

    void add(const core::Point& pos, uint16_t buttonMask);
    void flush();

    // Moves merged into a later one since the last call
    unsigned takeMerged();

  private:
    Sink sink;
    bool pending;
    core::Point pendingPos;
    bool sentAny;
    uint16_t lastMask;
    unsigned merged;
  };

}

#endif
