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

// -=- Socket.h - abstract base-class for any kind of network stream/socket

#ifndef __NETWORK_SOCKET_H__
#define __NETWORK_SOCKET_H__

#include <chrono>
#include <list>

#include <limits.h>

namespace rdr {
  class FdInStream;
  class FdOutStream;
}

namespace network {

  void initSockets();

  bool isSocketListening(int sock);

  class Socket {
  public:
    Socket(int fd);
    virtual ~Socket();

    rdr::FdInStream &inStream() {return *instream;}
    rdr::FdOutStream &outStream() {return *outstream;}
    int getFd();

    void shutdownRead();
    void shutdownWrite();
    bool isShutdownRead() const;
    bool isShutdownWrite() const;

    void cork(bool enable);

    // information about the remote end of the socket
    virtual const char* getPeerAddress() = 0; // a string e.g. "192.168.0.1"
    virtual const char* getPeerEndpoint() = 0; // <address>::<port>

    // Was there a "?" in the ConnectionFilter used to accept this Socket?
    void setRequiresQuery();
    bool requiresQuery() const;

  protected:
    Socket();

    void setFd(int fd);

  private:
    rdr::FdInStream* instream;
    rdr::FdOutStream* outstream;
    bool isShutdownRead_, isShutdownWrite_;
    bool queryConnection;
  };

  class ConnectionFilter {
  public:
    virtual bool verifyConnection(Socket* s) = 0;
    virtual ~ConnectionFilter() {}
  };

  class SocketListener {
  public:
    SocketListener(int fd);
    virtual ~SocketListener();

    // shutdown() stops the socket from accepting further connections
    void shutdown();

    // accept() returns a new Socket object if there is a connection
    // attempt in progress AND if the connection passes the filter
    // if one is installed.  Otherwise, returns 0.
    Socket* accept();

    // tryAccept() is accept() for a server's main loop: it never throws,
    // whatever a peer or the system does. Null means nothing was
    // accepted: refused (set if the filter turned the connection down)
    // or a failure, which is logged (at most once a second). If it was
    // for lack of resources (too
    // many open files, no buffers) the connection is still waiting, so
    // the listener pauses: until pauseRemaining() is 0, tryAccept() gives
    // null at once and the caller shouldn't wait on the listener, or the
    // loop would spin.
    Socket* tryAccept(bool* refused = nullptr);
    // Milliseconds until tryAccept() will try again, or 0
    int pauseRemaining();

    virtual int getMyPort() = 0;

    // setFilter() applies the specified filter to all new connections
    void setFilter(ConnectionFilter* f) {filter = f;}
    int getFd() {return fd;}

  protected:
    SocketListener();

    void listen(int fd);

    // createSocket() should create a new socket of the correct class
    // for the given file descriptor
    virtual Socket* createSocket(int fd) = 0;

  protected:
    int fd;
    ConnectionFilter* filter;

  private:
    void acceptFailed(const char* what, int err);

    bool paused;
    std::chrono::steady_clock::time_point pausedUntil;
    bool logged;
    std::chrono::steady_clock::time_point lastLog;
    unsigned unlogged;
  };

}

#endif // __NETWORK_SOCKET_H__
