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

// -=- AgentPipe.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <stdexcept>

#include <winsock2.h>
#include <windows.h>
#include <aclapi.h>
#include <bcrypt.h>
#include <sddl.h>

#include <core/Exception.h>
#include <core/LogWriter.h>
#include <core/i18n.h>

#include <winvnc/AgentPipe.h>

using namespace core;
using namespace rfb::win32;
using namespace winvnc;
using namespace herald::agent;

static LogWriter vlog("AgentPipe");

// The agent, and one or two -connect/-disconnect commands at a time
static const DWORD MaxInstances = 4;
static const DWORD PipeBuffer = 64 * 1024;
static const DWORD SendTimeout = 1000;

std::string winvnc::agentPipeName(DWORD session)
{
  char name[64];
  snprintf(name, sizeof(name), "\\\\.\\pipe\\HeraldVNC\\control\\%lu",
           (unsigned long)session);
  return name;
}

std::vector<uint8_t> winvnc::tokenUserSid(HANDLE token)
{
  std::vector<uint8_t> info;
  DWORD len = 0;

  GetTokenInformation(token, TokenUser, nullptr, 0, &len);
  if (len == 0)
    return {};
  info.resize(len);
  if (!GetTokenInformation(token, TokenUser, info.data(), len, &len))
    return {};

  PSID sid = ((TOKEN_USER*)info.data())->User.Sid;
  if (!IsValidSid(sid))
    return {};
  const uint8_t* p = (const uint8_t*)sid;
  return std::vector<uint8_t>(p, p + GetLengthSid(sid));
}

static DWORD tokenIntegrity(HANDLE token)
{
  std::vector<uint8_t> info;
  DWORD len = 0;

  GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &len);
  if (len == 0)
    return 0;
  info.resize(len);
  if (!GetTokenInformation(token, TokenIntegrityLevel, info.data(), len,
                           &len))
    return 0;

  PSID sid = ((TOKEN_MANDATORY_LABEL*)info.data())->Label.Sid;
  return *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
}

// An administrator whose token is elevated (not a filtered UAC token,
// where Administrators is there for denying only)
static bool isElevatedAdmin(HANDLE token)
{
  TOKEN_ELEVATION elevation;
  std::vector<uint8_t> info;
  DWORD len = 0;
  BYTE admins[SECURITY_MAX_SID_SIZE];
  DWORD size = sizeof(admins);

  if (!GetTokenInformation(token, TokenElevation, &elevation,
                           sizeof(elevation), &len) ||
      !elevation.TokenIsElevated)
    return false;
  if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, admins,
                          &size))
    return false;

  // Not CheckTokenMembership: the client only lets us identify it
  GetTokenInformation(token, TokenGroups, nullptr, 0, &len);
  if (len == 0)
    return false;
  info.resize(len);
  if (!GetTokenInformation(token, TokenGroups, info.data(), len, &len))
    return false;
  const TOKEN_GROUPS* groups = (const TOKEN_GROUPS*)info.data();
  for (DWORD i = 0; i < groups->GroupCount; i++) {
    if (EqualSid(groups->Groups[i].Sid, (PSID)admins) &&
        (groups->Groups[i].Attributes & SE_GROUP_ENABLED))
      return true;
  }
  return false;
}

static std::vector<uint8_t> ownSid()
{
  HANDLE token;
  std::vector<uint8_t> sid;

  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
    return {};
  sid = tokenUserSid(token);
  CloseHandle(token);
  return sid;
}

static std::string sidString(const std::vector<uint8_t>& sid)
{
  char* str;
  std::string result;

  if (sid.empty() || !ConvertSidToStringSidA((PSID)sid.data(), &str))
    return {};
  result = str;
  LocalFree(str);
  return result;
}


//
// -=- AgentServer
//

AgentServer::AgentServer(EventManager* em_, Handler* handler_)
  : em(em_), handler(handler_), session(0),
    writeEvent(CreateEvent(nullptr, TRUE, FALSE, nullptr)), running(false),
    listening(false), failed(false)
{
}

AgentServer::~AgentServer()
{
  stop();
}

bool AgentServer::start(const std::vector<uint8_t>& userSid_)
{
  stop();

  userSid = userSid_;
  if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) {
    vlog.error("ProcessIdToSessionId failed: %lu", GetLastError());
    return false;
  }

  running = true;
  failed = false;
  retry();
  return listening;
}

void AgentServer::retry()
{
  if (!running || listening)
    return;
  if (!createInstance(true))
    return;
  listening = true;
  failed = false;
  vlog.debug("Listening on %s for %s", agentPipeName(session).c_str(),
             userSid.empty() ? "nobody" : sidString(userSid).c_str());
}

void AgentServer::stop()
{
  for (Instance* in : instances) {
    closeInstance(in);
    delete in;
  }
  instances.clear();
  running = false;
  listening = false;
}

void AgentServer::disconnect(int client)
{
  if ((client >= 0) && ((size_t)client < instances.size()) &&
      instances[client]->connected)
    drop(instances[client]);
}

int AgentServer::clientCount() const
{
  int n = 0;
  for (const Instance* in : instances) {
    if (in->verified)
      n++;
  }
  return n;
}

bool AgentServer::createInstance(bool first)
{
  std::string self, user, sddl;
  PSECURITY_DESCRIPTOR sd;
  SECURITY_ATTRIBUTES sa;
  HANDLE pipe;
  DWORD flags;

  // SYSTEM and the server itself may do anything, the signed-in user may
  // read and write, and nothing below medium integrity gets in at all
  self = sidString(ownSid());
  if (self.empty()) {
    vlog.error("Unable to find the server's own user");
    return false;
  }
  sddl = "D:P(A;;GA;;;SY)(A;;GA;;;" + self + ")";
  user = sidString(userSid);
  if (!user.empty())
    sddl += "(A;;GRGW;;;" + user + ")";
  sddl += "S:(ML;;NWNR;;;ME)";

  if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
        sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
    vlog.error("Unable to build the pipe's security: %lu", GetLastError());
    return false;
  }
  sa.nLength = sizeof(sa);
  sa.lpSecurityDescriptor = sd;
  sa.bInheritHandle = FALSE;

  flags = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
  if (first)
    flags |= FILE_FLAG_FIRST_PIPE_INSTANCE;
  pipe = CreateNamedPipeA(agentPipeName(session).c_str(), flags,
                          PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT |
                          PIPE_REJECT_REMOTE_CLIENTS,
                          MaxInstances, PipeBuffer, PipeBuffer, 0, &sa);
  DWORD err = GetLastError();
  LocalFree(sd);

  if (pipe == INVALID_HANDLE_VALUE) {
    // The server keeps retrying, so only say it once
    if (!failed) {
      if (first && (err == ERROR_ACCESS_DENIED || err == ERROR_PIPE_BUSY))
        vlog.error(_("Another process has taken the command pipe name, so "
                     "-disconnect and -connect won't work"));
      else
        vlog.error("CreateNamedPipe failed: %lu", err);
    }
    failed = true;
    return false;
  }

  Instance* in = newInstance(pipe);
  if (!in)
    return false;
  listen(in);
  return true;
}

AgentServer::Instance* AgentServer::newInstance(HANDLE pipe)
{
  Instance* in = nullptr;

  // An ended private channel's place can be taken again
  for (Instance* old : instances) {
    if (old->dead) {
      in = old;
      break;
    }
  }
  if (!in) {
    in = new Instance;
    instances.push_back(in);
  }
  in->pipe = pipe;
  in->connected = in->verified = in->greeted = false;
  in->trusted = in->dead = in->admin = false;
  in->pending = false;
  in->messages = MessageBuffer();
  // Not "in->event = ...": the temporary Handle would close it
  if (!in->event.h)
    in->event.h = CreateEvent(nullptr, TRUE, FALSE, nullptr);
  ResetEvent(in->event);
  if (!em->addEvent(in->event, this)) {
    vlog.error("Unable to wait for the agent pipe");
    CloseHandle(pipe);
    in->pipe = INVALID_HANDLE_VALUE;
    in->dead = true;
    return nullptr;
  }
  return in;
}

HANDLE AgentServer::openChannel()
{
  unsigned char rnd[16];
  std::string name, self, sddl;
  PSECURITY_DESCRIPTOR sd;
  SECURITY_ATTRIBUTES sa = {}, inheritable = {};
  HANDLE pipe, client;

  // One agent at a time
  for (Instance* in : instances) {
    if (in->trusted && !in->dead)
      drop(in);
  }

  // A name nobody can guess; it only has to be unique, since nobody
  // but SYSTEM may open it and we take its one instance at once
  if (BCryptGenRandom(nullptr, rnd, sizeof(rnd),
                      BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
    vlog.error("Unable to make a name for the agent channel");
    return INVALID_HANDLE_VALUE;
  }
  name = "\\\\.\\pipe\\HeraldVNC\\agent\\";
  for (unsigned char c : rnd) {
    char hex[3];
    snprintf(hex, sizeof(hex), "%02x", c);
    name += hex;
  }

  self = sidString(ownSid());
  if (self.empty()) {
    vlog.error("Unable to find the server's own user");
    return INVALID_HANDLE_VALUE;
  }
  sddl = "D:P(A;;GA;;;SY)(A;;GA;;;" + self + ")";
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
        sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
    vlog.error("Unable to build the channel's security: %lu", GetLastError());
    return INVALID_HANDLE_VALUE;
  }
  sa.nLength = sizeof(sa);
  sa.lpSecurityDescriptor = sd;
  pipe = CreateNamedPipeA(name.c_str(),
                          PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
                          FILE_FLAG_FIRST_PIPE_INSTANCE,
                          PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT |
                          PIPE_REJECT_REMOTE_CLIENTS,
                          1, PipeBuffer, PipeBuffer, 0, &sa);
  LocalFree(sd);
  if (pipe == INVALID_HANDLE_VALUE) {
    vlog.error("Unable to create the agent channel: %lu", GetLastError());
    return INVALID_HANDLE_VALUE;
  }

  inheritable.nLength = sizeof(inheritable);
  inheritable.bInheritHandle = TRUE;
  client = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                       &inheritable, OPEN_EXISTING, FILE_FLAG_OVERLAPPED,
                       nullptr);
  if (client == INVALID_HANDLE_VALUE) {
    vlog.error("Unable to open the agent channel: %lu", GetLastError());
    CloseHandle(pipe);
    return INVALID_HANDLE_VALUE;
  }

  Instance* in = newInstance(pipe);
  if (!in) {
    CloseHandle(client);
    return INVALID_HANDLE_VALUE;
  }
  // Already connected (we are the client), and it's the agent
  in->connected = true;
  in->verified = true;
  in->trusted = true;
  read(in);
  vlog.debug("Opened the agent channel");
  return client;
}



void AgentServer::listen(Instance* in)
{
  in->connected = false;
  in->verified = false;
  in->greeted = false;
  in->admin = false;
  in->messages = MessageBuffer();
  memset(&in->ov, 0, sizeof(in->ov));
  in->ov.hEvent = in->event;
  ResetEvent(in->event);
  in->pending = false;

  if (ConnectNamedPipe(in->pipe, &in->ov)) {
    SetEvent(in->event);
    return;
  }
  switch (GetLastError()) {
  case ERROR_IO_PENDING:
    in->pending = true;
    break;
  case ERROR_PIPE_CONNECTED:
    // Connected between creating and listening: no I/O, so no signal
    SetEvent(in->event);
    break;
  default:
    vlog.error("ConnectNamedPipe failed: %lu", GetLastError());
    break;
  }
}

void AgentServer::read(Instance* in)
{
  memset(&in->ov, 0, sizeof(in->ov));
  in->ov.hEvent = in->event;
  // Completes through the event, whether at once or later. One that
  // fails at once (the client has just gone) never started, and must
  // not be waited for.
  in->pending = true;
  if (!ReadFile(in->pipe, in->readBuf, sizeof(in->readBuf), nullptr,
                &in->ov) && (GetLastError() != ERROR_IO_PENDING)) {
    in->pending = false;
    drop(in);
  }
}

void AgentServer::cancel(Instance* in)
{
  DWORD n;

  // Make sure nothing still writes into the OVERLAPPED
  if (in->pending) {
    CancelIoEx(in->pipe, &in->ov);
    GetOverlappedResult(in->pipe, &in->ov, &n, TRUE);
    in->pending = false;
  }
}

void AgentServer::closeInstance(Instance* in)
{
  if (in->pipe == INVALID_HANDLE_VALUE)
    return;
  cancel(in);
  em->removeEvent(in->event);
  DisconnectNamedPipe(in->pipe);
  CloseHandle(in->pipe);
  in->pipe = INVALID_HANDLE_VALUE;
}

void AgentServer::drop(Instance* in)
{
  if (in->verified)
    vlog.debug("Agent pipe client %d gone",
               (int)(std::find(instances.begin(), instances.end(), in) -
                     instances.begin()));
  // The agent's channel isn't for anyone else: close it for good
  if (in->trusted) {
    vlog.debug("Agent channel closed");
    closeInstance(in);
    in->connected = in->verified = in->greeted = false;
    in->trusted = false;
    in->dead = true;
    return;
  }
  cancel(in);
  DisconnectNamedPipe(in->pipe);
  listen(in);
}

void AgentServer::listenIfNeeded()
{
  size_t named = 0;
  for (Instance* in : instances) {
    if (in->trusted || in->dead)
      continue;
    if (!in->connected)
      return;
    named++;
  }
  if (named < MaxInstances)
    createInstance(false);
}

bool AgentServer::verify(Instance* in)
{
  ULONG clientSession;
  HANDLE token = nullptr;
  BOOL gotToken;
  std::vector<uint8_t> sid;
  DWORD integrity;
  bool elevatedAdmin;

  if (!GetNamedPipeClientSessionId(in->pipe, &clientSession) ||
      (clientSession != session)) {
    vlog.error(_("Refused an agent pipe client from another session"));
    return false;
  }

  if (userSid.empty()) {
    vlog.error(_("Refused an agent pipe client: nobody is signed in"));
    return false;
  }

  // Only long enough to look at who it is
  if (!ImpersonateNamedPipeClient(in->pipe)) {
    vlog.error("ImpersonateNamedPipeClient failed: %lu", GetLastError());
    return false;
  }
  gotToken = OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &token);
  if (!RevertToSelf()) {
    // We must not carry on as someone else
    vlog.error("RevertToSelf failed: %lu", GetLastError());
    abort();
  }
  if (!gotToken) {
    vlog.error("OpenThreadToken failed: %lu", GetLastError());
    return false;
  }

  sid = tokenUserSid(token);
  integrity = tokenIntegrity(token);
  elevatedAdmin = isElevatedAdmin(token);
  CloseHandle(token);

  if (sid != userSid) {
    vlog.error(_("Refused an agent pipe client running as %s"),
               sidString(sid).c_str());
    return false;
  }
  if (integrity < SECURITY_MANDATORY_MEDIUM_RID) {
    vlog.error(_("Refused a low integrity agent pipe client"));
    return false;
  }

  in->admin = elevatedAdmin;
  return true;
}

void AgentServer::processEvent(HANDLE event)
{
  Instance* in = nullptr;
  int index = 0;
  DWORD n;

  for (size_t i = 0; i < instances.size(); i++) {
    if (instances[i]->event.h == event) {
      in = instances[i];
      index = i;
      break;
    }
  }
  if (!in) {
    ResetEvent(event);
    return;
  }

  if (!in->connected) {
    // ERROR_PIPE_CONNECTED had no I/O to complete
    if (in->pending) {
      in->pending = false;
      if (!GetOverlappedResult(in->pipe, &in->ov, &n, FALSE)) {
        drop(in);
        return;
      }
    }
    in->connected = true;
    read(in);
    listenIfNeeded();
    return;
  }

  if (!in->pending) {
    ResetEvent(event);
    return;
  }
  in->pending = false;
  if (!GetOverlappedResult(in->pipe, &in->ov, &n, FALSE)) {
    drop(in);
    return;
  }

  // Nothing the client says counts until we know who it is, and we
  // can only find that out once it has said something. The agent's
  // channel is the agent by construction.
  bool first = !in->greeted;
  if (first) {
    if (!in->trusted) {
      if (!verify(in)) {
        drop(in);
        return;
      }
      in->verified = true;
    }
    in->greeted = true;
    vlog.debug("Agent pipe client %d connected%s", index,
               in->trusted ? " (the agent)" : "");
  }

  // Take the whole messages out first: a reply that fails drops the
  // client and its buffer, but a command that has already arrived (a
  // -disconnect that sends and quits at once) still counts
  std::vector<std::pair<MessageType, std::vector<uint8_t>>> received;
  MessageReader msg;
  bool bad;
  in->messages.feed(in->readBuf, n);
  while (in->messages.next(&msg))
    received.push_back({msg.type(), msg.payload()});
  bad = in->messages.bad();

  // Who it is, before a failed reply to it drops the client
  Handler::Sender from = { in->trusted, in->admin };
  if (first)
    handler->agentConnected(index);
  for (const auto& m : received) {
    MessageReader r(m.first, m.second.data(), m.second.size());
    handler->agentMessage(index, from, r);
  }

  if (!in->verified || in->dead)
    return;
  if (bad) {
    vlog.error(_("Malformed message on the agent pipe"));
    drop(in);
    return;
  }

  read(in);
}

void AgentServer::send(int client, MessageWriter& msg)
{
  const std::vector<uint8_t>& data = msg.data();

  for (size_t i = 0; i < instances.size(); i++) {
    Instance* in = instances[i];
    OVERLAPPED ov;
    DWORD n;

    if (!in->verified || ((client >= 0) && ((size_t)client != i)))
      continue;

    memset(&ov, 0, sizeof(ov));
    ov.hEvent = writeEvent;
    ResetEvent(writeEvent);
    if (!WriteFile(in->pipe, data.data(), data.size(), nullptr, &ov)) {
      if (GetLastError() != ERROR_IO_PENDING) {
        drop(in);
        continue;
      }
      if (WaitForSingleObject(writeEvent, SendTimeout) != WAIT_OBJECT_0) {
        // Not reading: don't let it hold up the server
        vlog.error(_("Agent pipe client %d is stuck, dropping it"), (int)i);
        CancelIoEx(in->pipe, &ov);
        GetOverlappedResult(in->pipe, &ov, &n, TRUE);
        drop(in);
        continue;
      }
    }
    if (!GetOverlappedResult(in->pipe, &ov, &n, FALSE) ||
        (n != data.size()))
      drop(in);
  }
}


//
// -=- AgentClient
//

AgentClient::AgentClient(bool requireSystem_)
  : requireSystem(requireSystem_), pipe(INVALID_HANDLE_VALUE),
    readEvent(CreateEvent(nullptr, TRUE, FALSE, nullptr)),
    writeEvent(CreateEvent(nullptr, TRUE, FALSE, nullptr)), reading(false)
{
}

AgentClient::~AgentClient()
{
  close();
}

void AgentClient::connect()
{
  DWORD session;
  ULONG serverSession;
  std::string name;
  PSID owner;
  PSECURITY_DESCRIPTOR sd;
  bool ownerOk;

  close();

  if (!ProcessIdToSessionId(GetCurrentProcessId(), &session))
    throw win32_error("ProcessIdToSessionId", GetLastError());
  name = agentPipeName(session);

  for (int attempt = 0; ; attempt++) {
    // Identification only: the server may look at who we are, but
    // never act as us
    pipe = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0,
                       nullptr, OPEN_EXISTING,
                       FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT |
                       SECURITY_IDENTIFICATION, nullptr);
    if (pipe != INVALID_HANDLE_VALUE)
      break;
    if ((GetLastError() != ERROR_PIPE_BUSY) || (attempt > 0))
      throw win32_error(_("Unable to reach the HeraldVNC server"),
                        GetLastError());
    WaitNamedPipeA(name.c_str(), 2000);
  }

  if (!GetNamedPipeServerSessionId(pipe, &serverSession) ||
      (serverSession != session)) {
    close();
    throw std::runtime_error(_("The HeraldVNC server pipe belongs to "
                               "another session"));
  }

  // Someone could have created the name before the server did
  if (GetSecurityInfo(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION,
                      &owner, nullptr, nullptr, nullptr, &sd) !=
      ERROR_SUCCESS) {
    close();
    throw std::runtime_error(_("Unable to check the HeraldVNC server pipe"));
  }
  ownerOk = IsWellKnownSid(owner, WinLocalSystemSid) ||
            IsWellKnownSid(owner, WinBuiltinAdministratorsSid);
  if (!ownerOk && !requireSystem) {
    std::vector<uint8_t> self = ownSid();
    ownerOk = !self.empty() && EqualSid(owner, (PSID)self.data());
  }
  LocalFree(sd);
  if (!ownerOk) {
    close();
    throw std::runtime_error(_("The HeraldVNC server pipe isn't owned by "
                               "the server"));
  }
}

void AgentClient::attach(HANDLE channel)
{
  DWORD session, mode;
  ULONG serverSession;

  close();

  if ((channel == nullptr) || (channel == INVALID_HANDLE_VALUE) ||
      (GetFileType(channel) != FILE_TYPE_PIPE) ||
      !GetNamedPipeHandleState(channel, &mode, nullptr, nullptr, nullptr,
                               nullptr, 0))
    throw std::runtime_error(_("The agent channel from the server isn't "
                               "a pipe"));
  if (!ProcessIdToSessionId(GetCurrentProcessId(), &session) ||
      !GetNamedPipeServerSessionId(channel, &serverSession))
    throw win32_error("GetNamedPipeServerSessionId", GetLastError());
  // The service's server runs in our session; nobody else could have
  // given us this handle, but check anyway
  if (serverSession != session)
    throw std::runtime_error(_("The agent channel belongs to another "
                               "session"));

  pipe = channel;
}

void AgentClient::close()
{
  DWORD n;

  if (pipe == INVALID_HANDLE_VALUE)
    return;
  if (reading) {
    CancelIoEx(pipe, &readOv);
    GetOverlappedResult(pipe, &readOv, &n, TRUE);
    reading = false;
  }
  CloseHandle(pipe);
  pipe = INVALID_HANDLE_VALUE;
  messages = MessageBuffer();
}

void AgentClient::send(MessageWriter& msg)
{
  const std::vector<uint8_t>& data = msg.data();
  OVERLAPPED ov;
  DWORD n;

  if (pipe == INVALID_HANDLE_VALUE)
    throw std::runtime_error(_("Not connected to the HeraldVNC server"));

  memset(&ov, 0, sizeof(ov));
  ov.hEvent = writeEvent;
  ResetEvent(writeEvent);
  if (!WriteFile(pipe, data.data(), data.size(), nullptr, &ov) &&
      (GetLastError() != ERROR_IO_PENDING))
    throw win32_error(_("Lost the HeraldVNC server"), GetLastError());
  if (!GetOverlappedResult(pipe, &ov, &n, TRUE) || (n != data.size()))
    throw win32_error(_("Lost the HeraldVNC server"), GetLastError());
}

bool AgentClient::receive(MessageReader* msg, DWORD timeoutMs,
                          HANDLE stopEvent)
{
  HANDLE events[2] = { readEvent, stopEvent };
  DWORD n, result;

  if (pipe == INVALID_HANDLE_VALUE)
    throw std::runtime_error(_("Not connected to the HeraldVNC server"));

  while (true) {
    if (messages.next(msg))
      return true;
    if (messages.bad())
      throw std::runtime_error(_("Malformed message from the HeraldVNC "
                                 "server"));

    if (!reading) {
      memset(&readOv, 0, sizeof(readOv));
      readOv.hEvent = readEvent;
      if (!ReadFile(pipe, readBuf, sizeof(readBuf), nullptr, &readOv) &&
          (GetLastError() != ERROR_IO_PENDING))
        throw win32_error(_("Lost the HeraldVNC server"), GetLastError());
      reading = true;
    }

    result = WaitForMultipleObjects(stopEvent ? 2 : 1, events, FALSE,
                                    timeoutMs);
    if (result == WAIT_TIMEOUT || result == WAIT_OBJECT_0 + 1)
      return false;
    if (result != WAIT_OBJECT_0)
      throw win32_error("WaitForMultipleObjects", GetLastError());

    reading = false;
    if (!GetOverlappedResult(pipe, &readOv, &n, FALSE))
      throw win32_error(_("Lost the HeraldVNC server"), GetLastError());
    messages.feed(readBuf, n);
  }
}
