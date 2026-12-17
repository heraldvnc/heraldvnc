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

#include <assert.h>

#include <map>

#include <HeraldAccess.h>

#include "AgentSource.h"

static std::map<GSource*, AgentSource*> sources;

GSourceFuncs AgentSource::sourceFuncs {
  .prepare = [](GSource* source, int* timeout) {
    assert(sources.count(source) != 0);
    return sources[source]->prepare(timeout);
  },
  .check = [](GSource* source) {
    assert(sources.count(source) != 0);
    return sources[source]->check();
  },
  .dispatch = [](GSource* source, GSourceFunc, void*) {
    assert(sources.count(source) != 0);
    return sources[source]->dispatch();
  },
  .finalize = nullptr,
  .closure_callback = nullptr,
  .closure_marshal = nullptr
};

AgentSource::AgentSource(HeraldAccess* access_)
  : access(access_), polling(false)
{
  pollFd.fd = -1;
  pollFd.events = 0;
  pollFd.revents = 0;
  source = g_source_new(&sourceFuncs, sizeof(GSource));
  sources[source] = this;
}

AgentSource::~AgentSource()
{
  sources.erase(source);
  g_source_destroy(source);
  g_source_unref(source);
}

void AgentSource::attach(GMainContext* context)
{
  g_source_attach(source, context);
}

// The channel changes only when the agent starts again; what we wait
// for changes often, and the main loop reads it from pollFd each time,
// so that needs no call (which would wake the loop at once)
void AgentSource::watch()
{
  int fd = access->fd();

  if (polling && (pollFd.fd != fd)) {
    g_source_remove_poll(source, &pollFd);
    polling = false;
  }
  if (!polling && (fd >= 0)) {
    pollFd.fd = fd;
    pollFd.revents = 0;
    g_source_add_poll(source, &pollFd);
    polling = true;
  }

  pollFd.events = G_IO_IN | G_IO_HUP | G_IO_ERR;
  if (access->wantsWrite())
    pollFd.events |= G_IO_OUT;
}

int AgentSource::prepare(int* timeout)
{
  // The agent, the prompts' countdowns and the access timers
  *timeout = access->service();
  watch();

  return FALSE;
}

int AgentSource::check()
{
  return polling && (pollFd.revents != 0);
}

int AgentSource::dispatch()
{
  int fd = pollFd.fd;
  unsigned short revents = pollFd.revents;

  pollFd.revents = 0;

  if (revents & G_IO_OUT)
    access->handleWrite();
  if ((access->fd() == fd) && (revents & (G_IO_IN | G_IO_HUP | G_IO_ERR)))
    access->handleRead();

  watch();

  return G_SOURCE_CONTINUE;
}
