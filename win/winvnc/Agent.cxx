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

// -=- Agent.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdexcept>

#include <core/LogWriter.h>
#include <core/i18n.h>

#include "Agent.h"
#include "STrayIcon.h"
#include "resource.h"

using namespace core;
using namespace rfb::win32;
using namespace winvnc;
using namespace herald::agent;

static LogWriter vlog("Agent");

// Ask the server for its state this often (the tray polls our copy)
static const DWORD RefreshInterval = 1000;

Agent::Agent(HANDLE channel_)
  : pipe(true), channel(channel_), tray(nullptr), notifier(nullptr),
    prompt(nullptr),
    policy(0), inUse(false),
    outgoingEvent(CreateEvent(nullptr, FALSE, FALSE, nullptr)), quit(false)
{
}

Agent::~Agent()
{
  delete prompt;
  delete notifier;
  delete tray;
}

int Agent::run()
{
  // One agent per session: the server starts only one. No named mutex
  // to check that, which any program could create first.
  // Only the channel the server handed us: never a pipe found by name,
  // which someone else could have created
  try {
    pipe.attach(channel);
  } catch (std::exception& e) {
    vlog.error(_("The agent must be started by the HeraldVNC service: %s"),
               e.what());
    return 1;
  }

  try {
    // The server only listens to us once we have said something
    MessageWriter hello(MsgRefresh);
    pipe.send(hello);

    // The tray comes with the server's Hello, if it wants one
    notifier = new Notifier(this);
    prompt = new PromptWindow(this, false);

    ULONGLONG lastRefresh = GetTickCount64();
    while (true) {
      MessageReader msg;

      // Send whatever the tray asked for
      std::deque<MessageWriter> toSend;
      {
        const std::lock_guard<std::mutex> a(lock);
        if (quit)
          break;
        toSend.swap(outgoing);
      }
      for (MessageWriter& w : toSend)
        pipe.send(w);

      // The refresh is also our heartbeat: only while every window we
      // show answers, since a hung one shows nothing (D47)
      if (GetTickCount64() - lastRefresh >= RefreshInterval) {
        if ((!tray || tray->responsive()) && notifier->responsive() &&
            prompt->responsive()) {
          MessageWriter refresh(MsgRefresh);
          pipe.send(refresh);
        } else {
          vlog.error(_("A window of ours isn't answering"));
        }
        lastRefresh = GetTickCount64();
      }

      if (pipe.receive(&msg, RefreshInterval, outgoingEvent))
        handle(msg);
    }
  } catch (std::exception& e) {
    vlog.info(_("The server has gone: %s"), e.what());
  }

  pipe.close();
  return 0;
}

void Agent::handle(MessageReader& msg)
{
  switch (msg.type()) {
  case MsgHello:
    {
      Notifier::Settings settings;
      uint16_t version = msg.u16();
      uint32_t flags = msg.u32();
      settings.toastSeconds = msg.u8();
      settings.banner = msg.u8() != 0;
      // Added later: an older server leaves it out
      if (!msg.complete()) {
        uint8_t size = msg.u8();
        if (size <= (uint8_t)Notifier::BannerSize::Large)
          settings.bannerSize = (Notifier::BannerSize)size;
      }
      // A newer server may add fields at the end
      if (!msg.ok())
        break;
      if (version != ProtocolVersion)
        vlog.info(_("The server speaks agent protocol %u, we speak %u"),
                  version, ProtocolVersion);
      settings.indicatorOff = flags & PolicyIndicatorOff;
      settings.bannerReserve = flags & PolicyBannerReserveSpace;
      {
        const std::lock_guard<std::mutex> a(lock);
        policy = flags;
      }
      notifier->setSettings(settings);
      toastSeconds = settings.toastSeconds;
      indicatorOff = settings.indicatorOff;
      prompt->setAnnounceSeconds(indicatorOff ? 0 : toastSeconds);

      // The tray icon only if the server wants one; everything else we
      // show stays either way
      if (!(flags & PolicyNoTrayIcon) && !tray) {
        tray = new STrayIconThread(*this, IDI_ICON, IDI_CONNECTED,
                                   IDI_ICON_DISABLE, IDI_CONNECTED_DISABLE,
                                   IDI_CONNECTED_BLINK, IDR_TRAY);
      } else if ((flags & PolicyNoTrayIcon) && tray) {
        delete tray;
        tray = nullptr;
      }
      return;
    }

  case MsgPrompts:
    {
      int minutes;
      std::vector<access::Prompt> prompts;
      if (!readPrompts(msg, &minutes, &prompts))
        break;
      prompt->update(minutes, prompts);
      return;
    }

  case MsgAccess:
    {
      AccessState st;
      if (!readAccess(msg, &st))
        break;
      const std::lock_guard<std::mutex> a(lock);
      access = st;
      return;
    }

  case MsgSessions:
    {
      std::vector<Session> sessions;
      if (!readSessions(msg, &sessions))
        break;
      // The banner, and the notice in the prompt's own window: a new
      // connection is announced there unless a question says it already
      bool announce = hasNewSession(shownSessions, sessions);
      shownSessions = sessions;
      notifier->update(sessions);
      prompt->setSessions(sessions);
      if (announce && (toastSeconds > 0) && !indicatorOff)
        prompt->announce(sessions, toastSeconds);
      return;
    }

  case MsgStatus:
    {
      bool used = msg.u8() != 0;
      msg.u8();  // accepting new clients; the Clients message has it too
      std::string tip = msg.str();
      if (!msg.complete())
        break;
      {
        const std::lock_guard<std::mutex> a(lock);
        inUse = used;
      }
      if (tray && !tip.empty())
        tray->setToolTip(tip.c_str());
      return;
    }

  case MsgClients:
    {
      bool acceptNew;
      std::vector<ClientEntry> entries;
      if (!readClients(msg, &acceptNew, &entries, true))
        break;
      const std::lock_guard<std::mutex> a(lock);
      clients.Clear();
      clients.setDisable(!acceptNew);
      for (const ClientEntry& e : entries)
        clients.addInfo(e.id, e.address.c_str(), e.status, e.name.c_str(),
                        e.since);
      return;
    }

  default:
    // Newer servers may say more than we understand
    return;
  }

  throw std::runtime_error(_("Malformed message from the server"));
}

void Agent::queue(MessageWriter& msg)
{
  const std::lock_guard<std::mutex> a(lock);
  outgoing.push_back(msg);
  SetEvent(outgoingEvent);
}

bool Agent::getClientsInfo(ListConnInfo* info)
{
  const std::lock_guard<std::mutex> a(lock);
  info->Copy(&clients);
  // Copy() doesn't take the flag along from an empty list
  info->setDisable(clients.getDisable());
  return true;
}

bool Agent::setClientsStatus(ListConnInfo* info)
{
  std::vector<ClientEntry> entries;

  if (!info->Empty()) {
    for (info->iBegin(); !info->iEnd(); info->iNext())
      entries.push_back({info->iGetConn(), "",
                         (uint8_t)info->iGetStatus(), "", 0});
  }

  MessageWriter msg(MsgSetClients);
  writeClients(msg, !info->getDisable(), entries, false);
  queue(msg);

  // Show the change straight away; the server's answer confirms it
  const std::lock_guard<std::mutex> a(lock);
  clients.setDisable(info->getDisable());
  return true;
}

bool Agent::disconnectClients(const char* /*reason*/)
{
  MessageWriter msg(MsgDisconnectAll);
  queue(msg);
  return true;
}

bool Agent::isServerInUse() const
{
  const std::lock_guard<std::mutex> a(lock);
  return inUse;
}

void Agent::stop()
{
  // The tray's Close stops the service instead (isService()); this is
  // only used to end the agent
  const std::lock_guard<std::mutex> a(lock);
  quit = true;
  SetEvent(outgoingEvent);
}

bool Agent::optionsDisabled() const
{
  const std::lock_guard<std::mutex> a(lock);
  return policy & PolicyDisableOptions;
}

bool Agent::indicatorDisabled() const
{
  const std::lock_guard<std::mutex> a(lock);
  return policy & PolicyIndicatorOff;
}

void Agent::disconnectSession(uint64_t id)
{
  bool acceptNew;
  {
    const std::lock_guard<std::mutex> a(lock);
    acceptNew = !clients.getDisable();
  }
  MessageWriter msg(MsgSetClients);
  writeClients(msg, acceptNew, {{id, "", ClientDisconnect, "", 0}}, false);
  queue(msg);
}

void Agent::promptBusy(const std::vector<uint64_t>& ids)
{
  MessageWriter msg(MsgPromptBusy);
  writeBusy(msg, ids);
  queue(msg);
}

void Agent::answerPrompt(uint64_t id, bool approve, int minutes)
{
  MessageWriter msg(MsgAnswer);
  msg.u64(id);
  msg.u8(approve);
  msg.u16(minutes);
  queue(msg);
}

AccessState Agent::accessState() const
{
  const std::lock_guard<std::mutex> a(lock);
  return access;
}

void Agent::raiseMode(access::Mode mode)
{
  MessageWriter msg(MsgRaiseMode);
  msg.u8((uint8_t)mode);
  queue(msg);
}

void Agent::giveControl(uint64_t id)
{
  MessageWriter msg(MsgGiveControl);
  msg.u64(id);
  queue(msg);
}

void Agent::reverseConnect(const std::string& host)
{
  MessageWriter msg(MsgReverseConnect);
  msg.str(host);
  queue(msg);
}

void Agent::launchTool(Tool tool)
{
  // The server starts it: we can't hand the user an ordinary token
  MessageWriter msg(MsgLaunch);
  msg.u8((uint8_t)tool);
  queue(msg);
}

void Agent::bannerCovered(const std::string& by, bool covered)
{
  // The server logs it, where the user can't change it
  MessageWriter msg(MsgBannerCovered);
  msg.u8(covered);
  msg.str(by);
  queue(msg);
}

void Agent::disconnectAllSessions()
{
  MessageWriter msg(MsgDisconnectAll);
  queue(msg);
}

bool Agent::closeDisabled() const
{
  const std::lock_guard<std::mutex> a(lock);
  return policy & PolicyDisableClose;
}

bool Agent::addClientShown() const
{
  const std::lock_guard<std::mutex> a(lock);
  return policy & PolicyShowAddClient;
}
