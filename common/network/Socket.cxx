/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
 * Copyright 2026 Mike Brady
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

#ifdef WIN32
//#include <io.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#define errorNumber WSAGetLastError()
#define SHUT_RD SD_RECEIVE
#define SHUT_WR SD_SEND
#define SHUT_RDWR SD_BOTH
#else
#define errorNumber errno
#define closesocket close
#include <sys/socket.h>
#include <unistd.h>
#include <signal.h>
#include <fcntl.h>
#include <errno.h>
#endif

#include <core/Exception.h>
#include <core/LogWriter.h>
#include <core/i18n.h>

#include <rdr/FdInStream.h>
#include <rdr/FdOutStream.h>

#include <network/Socket.h>

using namespace network;

static core::LogWriter vlog("Socket");

// -=- Socket initialisation
static bool socketsInitialised = false;
void network::initSockets() {
  if (socketsInitialised)
    return;
#ifdef WIN32
  WORD requiredVersion = MAKEWORD(2,0);
  WSADATA initResult;
  
  if (WSAStartup(requiredVersion, &initResult) != 0)
    throw core::socket_error(_("Failed to initialize Winsock"), errorNumber);
#else
  signal(SIGPIPE, SIG_IGN);
#endif
  socketsInitialised = true;
}

bool network::isSocketListening(int sock)
{
  int listening = 0;
  socklen_t listening_size = sizeof(listening);
  if (getsockopt(sock, SOL_SOCKET, SO_ACCEPTCONN,
                 (char *)&listening, &listening_size) < 0)
    return false;
  return listening != 0;
}

Socket::Socket(int fd)
  : instream(nullptr), outstream(nullptr),
    isShutdownRead_(false), isShutdownWrite_(false),
    queryConnection(false)
{
  initSockets();
  setFd(fd);
}

Socket::Socket()
  : instream(nullptr), outstream(nullptr),
    isShutdownRead_(false), isShutdownWrite_(false),
    queryConnection(false)
{
  initSockets();
}

Socket::~Socket()
{
  if (instream && outstream)
    closesocket(getFd());
  delete instream;
  delete outstream;
}

int Socket::getFd()
{
  return outstream->getFd();
}

void Socket::shutdownRead()
{
  instream->skip(instream->avail());

  isShutdownRead_ = true;
  ::shutdown(getFd(), SHUT_RD);
}

// if shutdownWrite() is overridden then the override MUST call on to here
void Socket::shutdownWrite()
{
  try {
    if (outstream->hasBufferedData()) {
      outstream->cork(false);
      outstream->flush();
      if (outstream->hasBufferedData())
        vlog.error(_("Failed to flush remaining socket data on close"));
    }
  } catch (std::exception& e) {
    vlog.error(_("Failed to flush remaining socket data on close: %s"),
               e.what());
  }

  isShutdownWrite_ = true;
  ::shutdown(getFd(), SHUT_WR);
}

bool Socket::isShutdownRead() const
{
  return isShutdownRead_;
}

bool Socket::isShutdownWrite() const
{
  return isShutdownWrite_;
}

void Socket::cork(bool enable)
{
  outstream->cork(enable);
}

// Was there a "?" in the ConnectionFilter used to accept this Socket?
void Socket::setRequiresQuery()
{
  queryConnection = true;
}

bool Socket::requiresQuery() const
{
  return queryConnection;
}

void Socket::setFd(int fd)
{
#ifndef WIN32
  // - By default, close the socket on exec()
  fcntl(fd, F_SETFD, FD_CLOEXEC);
#endif

  instream = new rdr::FdInStream(fd);
  outstream = new rdr::FdOutStream(fd);
  isShutdownRead_ = false;
  isShutdownWrite_ = false;
}

SocketListener::SocketListener(int fd_)
  : fd(fd_), filter(nullptr), paused(false), logged(false), unlogged(0)
{
  initSockets();
}

SocketListener::SocketListener()
  : fd(-1), filter(nullptr), paused(false), logged(false), unlogged(0)
{
  initSockets();
}

SocketListener::~SocketListener()
{
  if (fd != -1)
    closesocket(fd);
}

void SocketListener::shutdown()
{
#ifdef WIN32
  closesocket(fd);
  fd = -1;
#else
  ::shutdown(fd, SHUT_RDWR);
#endif
}

Socket* SocketListener::accept() {
  int new_sock = -1;

  // Accept an incoming connection
  if ((new_sock = ::accept(fd, nullptr, nullptr)) < 0)
    throw core::socket_error(_("Failed to accept new connection"),
                             errorNumber);

  // Create the socket object & check connection is allowed
  Socket* s;
  try {
    s = createSocket(new_sock);
  } catch (std::exception&) {
    closesocket(new_sock);
    throw;
  }
  try {
    if (filter && !filter->verifyConnection(s)) {
      delete s;
      return nullptr;
    }
  } catch (std::exception&) {
    delete s;
    throw;
  }

  return s;
}

// How long a listener rests after running out of resources: long enough
// not to spin, short enough not to matter once they're back
static const int AcceptPauseMs = 100;

Socket* SocketListener::tryAccept(bool* refused)
{
  if (refused)
    *refused = false;
  if (pauseRemaining())
    return nullptr;

  try {
    Socket* s = accept();
    if (!s && refused)
      *refused = true;
    return s;
  } catch (core::socket_error& e) {
    acceptFailed(e.what(), e.err);
  } catch (std::exception& e) {
    acceptFailed(e.what(), 0);
  }
  return nullptr;
}

int SocketListener::pauseRemaining()
{
  if (!paused)
    return 0;

  auto left = std::chrono::duration_cast<std::chrono::microseconds>(
    pausedUntil - std::chrono::steady_clock::now()).count();
  if (left <= 0) {
    paused = false;
    return 0;
  }
  // Round up, or a caller would wait 0 ms and spin
  return (int)((left + 999) / 1000);
}

void SocketListener::acceptFailed(const char* what, int err)
{
  auto now = std::chrono::steady_clock::now();
  bool resources;

#ifdef WIN32
  resources = (err == WSAEMFILE) || (err == WSAENOBUFS);
#else
  resources = (err == EMFILE) || (err == ENFILE) ||
              (err == ENOBUFS) || (err == ENOMEM);
#endif

  if (resources) {
    paused = true;
    pausedUntil = now + std::chrono::milliseconds(AcceptPauseMs);
  }

  // A peer can cause these as often as it likes, so don't let it fill
  // the log
  if (logged && (now - lastLog < std::chrono::seconds(1))) {
    unlogged++;
    return;
  }
  if (unlogged)
    vlog.error(_("%s (and %u more since the last report)"), what, unlogged);
  else
    vlog.error("%s", what);
  logged = true;
  lastLog = now;
  unlogged = 0;
}

void SocketListener::listen(int sock)
{
  // - Set it to be a listening socket
  if (::listen(sock, 5) < 0) {
    int e = errorNumber;
    closesocket(sock);
    throw core::socket_error(
      _("Failed to set socket to listening mode"), e);
  }

  fd = sock;
}
