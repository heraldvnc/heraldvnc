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

// -=- AgentSource.h
//
// Runs HeraldAccess in the GLib main loop: its channel to the agent,
// and its timers through service().

#ifndef __W0_AGENT_SOURCE_H__
#define __W0_AGENT_SOURCE_H__

#include <glib.h>

class HeraldAccess;

class AgentSource {
public:
  AgentSource(HeraldAccess* access);
  ~AgentSource();

  void attach(GMainContext* context);

private:
  void watch();
  int prepare(int* timeout);
  int check();
  int dispatch();

private:
  HeraldAccess* access;
  GSource* source;
  GPollFD pollFd;
  bool polling;
  static GSourceFuncs sourceFuncs;
};

#endif
