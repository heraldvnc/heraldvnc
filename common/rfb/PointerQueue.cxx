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

#include <rfb/PointerQueue.h>

using namespace rfb;

PointerQueue::PointerQueue(Sink sink_)
  : sink(sink_), pending(false), sentAny(false), lastMask(0), merged(0)
{
}

void PointerQueue::add(const core::Point& pos, uint16_t buttonMask)
{
  if (sentAny && (buttonMask == lastMask)) {
    // A move: the latest position wins
    if (pending)
      merged++;
    pending = true;
    pendingPos = pos;
    return;
  }

  // The buttons change (or this is the first event): in order, at once
  flush();
  sentAny = true;
  lastMask = buttonMask;
  sink(pos, buttonMask);
}

void PointerQueue::flush()
{
  if (!pending)
    return;
  pending = false;
  sink(pendingPos, lastMask);
}

unsigned PointerQueue::takeMerged()
{
  unsigned n = merged;
  merged = 0;
  return n;
}
