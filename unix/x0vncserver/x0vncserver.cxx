/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
 * Copyright (C) 2004-2008 Constantin Kaplinsky.  All Rights Reserved.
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

// FIXME: Check cases when screen width/height is not a multiply of 32.
//        e.g. 800x600.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>
#include <strings.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <poll.h>
#include <unistd.h>
#include <errno.h>
#include <pwd.h>

#include <map>
#include <memory>
#include <vector>

#include <core/Configuration.h>
#include <core/Logger_stdio.h>
#include <core/LogWriter.h>
#include <core/Timer.h>
#include <core/i18n.h>

#include <rdr/FdInStream.h>
#include <rdr/FdOutStream.h>

#ifdef HAVE_PAM
#include <rfb/UnixPasswordValidator.h>
#endif
#include <rfb/SecurityServer.h>
#ifdef HAVE_NETTLE
#include <rfb/SSecurityRSAAES.h>
#endif
#include <rfb/VNCServerST.h>

#include <network/TcpSocket.h>
#include <network/UnixSocket.h>

#ifdef HAVE_LIBSYSTEMD
#  include <systemd/sd-daemon.h>
#endif

#include <signal.h>
#include <X11/X.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include "XDesktop.h"
#include <HeraldAccess.h>
#include <HeraldSettings.h>
#include "Geometry.h"
#include "Image.h"
#include "PollingScheduler.h"

static core::LogWriter vlog("Main");

static const char* defaultDesktopName();

core::IntParameter
  pollingCycle("PollingCycle",
               _("Milliseconds per one polling cycle; actual interval "
                 "may be dynamically adjusted to satisfy "
                 "MaxProcessorUsage setting"),
               30, 0, INT_MAX);
core::IntParameter
  maxProcessorUsage("MaxProcessorUsage",
                    _("Maximum percentage of CPU time to be consumed"),
                    35, 0, 100);
core::StringParameter
  desktopName("desktop",
              _("Name of VNC desktop"),
              defaultDesktopName());
core::StringParameter
  displayname("display", _("The X display to use"), "");
core::IntParameter
  rfbport("rfbport",
          _("TCP port to listen for RFB protocol"),
          5900, -1, 65535);
core::StringParameter
  rfbunixpath("rfbunixpath",
              _("UNIX socket path to listen for RFB protocol"),
              "");
core::IntParameter
  rfbunixmode("rfbunixmode",
              _("UNIX socket access mode"),
              0600, 0000, 0777);
core::StringParameter
  hostsFile("HostsFile", _("File with IP access control rules"), "");
core::BoolParameter
  localhostOnly("localhost",
                _("Only allow connections from localhost"),
                false);
core::StringParameter
  interface("interface",
            _("Listen on the specified network address"),
            "all");

static const char* defaultDesktopName()
{
  long host_max = sysconf(_SC_HOST_NAME_MAX);
  if (host_max < 0)
    return "";

  std::vector<char> hostname(host_max + 1);
  if (gethostname(hostname.data(), hostname.size()) == -1)
    return "";

  struct passwd* pwent = getpwuid(getuid());
  if (pwent == nullptr)
    return "";

  int len = snprintf(nullptr, 0, "%s@%s", pwent->pw_name, hostname.data());
  if (len < 0)
    return "";

  char* name = new char[len + 1];

  snprintf(name, len + 1, "%s@%s", pwent->pw_name, hostname.data());

  return name;
}


//
// Allow the main loop terminate itself gracefully on receiving a signal.
//

static bool caughtSignal = false;

static void CleanupSignalHandler(int /*sig*/)
{
  caughtSignal = true;
}

static bool hasSystemdListeners()
{
#ifdef HAVE_LIBSYSTEMD
  // This also returns true on errors, because we then assume we were
  // meant to use systemd but failed somewhere
  return sd_listen_fds(0) != 0;
#else
  return false;
#endif
}

static int createSystemdListeners(std::list<network::SocketListener*> *listeners)
{
#ifdef HAVE_LIBSYSTEMD
  int count = sd_listen_fds(0);
  if (count < 0) {
    vlog.error(_("Error getting listening sockets from systemd: %s"),
               strerror(-count));
    return count;
  }

  for (int i = 0; i < count; ++i)
      listeners->push_back(new network::TcpListener(SD_LISTEN_FDS_START + i));

  return count;
#else
  (void)listeners;
  return 0;
#endif
}


class FileTcpFilter : public network::TcpFilter
{

public:

  FileTcpFilter(const char *fname)
    : TcpFilter("-"), fileName(nullptr), lastModTime(0)
  {
    if (fname != nullptr)
      fileName = strdup((char *)fname);
  }

  virtual ~FileTcpFilter()
  {
    if (fileName != nullptr)
      free(fileName);
  }

  bool verifyConnection(network::Socket* s) override
  {
    if (!reloadRules()) {
      vlog.error(_("Could not read IP filtering rules, "
                   "rejecting all clients"));
      filter.clear();
      filter.push_back(parsePattern("-"));
      return false;
    }

    return TcpFilter::verifyConnection(s);
  }

protected:

  bool reloadRules()
  {
    if (fileName == nullptr)
      return true;

    struct stat st;
    if (stat(fileName, &st) != 0)
      return false;

    if (st.st_mtime != lastModTime) {
      // Actually reload only if the file was modified
      FILE *fp = fopen(fileName, "r");
      if (fp == nullptr)
        return false;

      // Remove all the rules from the parent class
      filter.clear();

      // Parse the file contents adding rules to the parent class. A line
      // that is too long or can't be parsed fails the whole file (the
      // caller then rejects everyone): a cut or skipped rule could let
      // in an address it was meant to keep out.
      char buf[256];
      bool tooLong;
      try {
        while (readLine(buf, sizeof(buf), fp, &tooLong)) {
          if (tooLong)
            throw std::runtime_error(_("Line too long"));
          if (buf[0] && strchr("+-?", buf[0])) {
            filter.push_back(parsePattern(buf));
          }
        }
      } catch (std::exception& e) {
        vlog.error(_("Invalid rule in %s: %s"), fileName, e.what());
        fclose(fp);
        return false;
      }

      fclose(fp);
      lastModTime = st.st_mtime;
    }
    return true;
  }

protected:

  char *fileName;
  time_t lastModTime;

private:

  //
  // A line longer than the buffer is cut, and *tooLong says so.
  //

  bool readLine(char *buf, int bufSize, FILE *fp, bool *tooLong)
  {
    *tooLong = false;

    if (fp == nullptr || buf == nullptr || bufSize == 0)
      return false;

    if (fgets(buf, bufSize, fp) == nullptr)
      return false;

    char *ptr = strchr(buf, '\n');
    if (ptr != nullptr) {
      *ptr = '\0';              // remove newline at the end
    } else {
      if (!feof(fp)) {
        *tooLong = true;
        int c;
        do {                    // skip the rest of a long line
          c = getc(fp);
        } while (c != '\n' && c != EOF);
      }
    }
    return true;
  }

};

char* programName;

static void printVersion(FILE *fp)
{
  fprintf(fp, _("HeraldVNC server for X11 v%s\n"
               "Built on: %s\n"
               "Copyright (C) %d Mike Brady\n"
               "Portions copyright (C) 1999-%d the TigerVNC team and others\n"
               "This is free software under the GNU GPL, version 2 or later,\n"
               "and comes with NO WARRANTY.\n"),
          HERALDVNC_VERSION, BUILD_TIMESTAMP, 2026, 2026);
}

static void usage()
{
  printVersion(stderr);
  fprintf(stderr,
          _("\n"
            "Usage: %s [<parameters>]\n"
            "       %s --version\n"),
          programName, programName);
  fprintf(stderr,
          _("\n"
            "Parameters can be turned on with -<param> or off with -<param>=0\n"
            "Parameters which take a value can be specified as "
            "-<param> <value>\n"
            "Other valid forms are <param>=<value> -<param>=<value> "
            "--<param>=<value>\n"
            "Parameter names are case-insensitive.  The parameters are:\n\n"));
  core::Configuration::listParams(79, 14);
  exit(1);
}

int main(int argc, char** argv)
{
  setlocale(LC_ALL, "");

  core::initStdIOLoggers();
  core::LogWriter::setLogParams("*:stderr:30");

  programName = argv[0];
  Display* dpy;

  // Assume different defaults when socket activated
  if (hasSystemdListeners())
    rfbport.setParam(-1);

  // The settings files first: the administrator's values can't be
  // changed after, by the user's file or the command line (D119)
  bool settingsOk = herald::settings::load();

  for (int i = 1; i < argc;) {
    int ret;

    herald::settings::checkArg(argv[i]);
    ret = core::Configuration::handleParamArg(argc, argv, i);
    if (ret > 0) {
      i += ret;
      continue;
    }

    if (strcmp(argv[i], "-h") == 0 ||
        strcmp(argv[i], "-help") == 0 ||
        strcmp(argv[i], "--help") == 0) {
      usage();
    }

    if (strcmp(argv[i], "-v") == 0 ||
        strcmp(argv[i], "-version") == 0 ||
        strcmp(argv[i], "--version") == 0) {
      printVersion(stdout);
      return 0;
    }

    if (argv[i][0] == '-') {
      fprintf(stderr, _("%s: Unrecognized option '%s'\n"),
              programName, argv[i]);
      fprintf(stderr, _("See '%s --help' for more information.\n"),
              programName);
      exit(1);
    }

    fprintf(stderr, _("%s: Extra argument '%s'\n"), programName, argv[i]);
    fprintf(stderr, _("See '%s --help' for more information.\n"),
            programName);
    exit(1);
  }

  if (!settingsOk)
    return 1;

  // Nothing to log in with: say what to set and open no port (D118). A
  // clean exit, so that systemd doesn't restart it; the next login does.
  if (!herald::settings::configured()) {
    herald::settings::logNotConfigured("heraldvnc-x0");
    return 0;
  }

  const char *displayName = XDisplayName(displayname);
  if (!(dpy = XOpenDisplay(displayname))) {
    // FIXME: Why not vlog.error(...)?
    fprintf(stderr, _("%s: Unable to open display \"%s\"\n"),
            programName, displayName);
    exit(1);
  }

#ifdef HAVE_PAM
  rfb::UnixPasswordValidator::setDisplayName(displayName);
#endif

  signal(SIGHUP, CleanupSignalHandler);
  signal(SIGINT, CleanupSignalHandler);
  signal(SIGTERM, CleanupSignalHandler);

  std::list<network::SocketListener*> listeners;

  try {
    // Only the old connection dialog needs a font
    TXWindow::init(dpy, "heraldvnc-x0", !HeraldAccess::enabled());
    Geometry geo(DisplayWidth(dpy, DefaultScreen(dpy)),
                 DisplayHeight(dpy, DefaultScreen(dpy)));
    if (geo.getRect().is_empty()) {
      vlog.error(_("Invalid geometry"));
      return 1;
    }
    XDesktop desktop(dpy, &geo);

    rfb::VNCServerST server(desktopName, &desktop);

#ifdef HAVE_NETTLE
    // The key's fingerprints as viewers show them, for people to compare
    // (D94). Only with a key to read: there is no default key here.
    for (core::EnumListEntry e : rfb::SecurityServer::secTypes) {
      if (strncasecmp(e.getValueStr().c_str(), "RA2", 3) != 0 ||
          strlen(rfb::SSecurityRSAAES::keyFile) == 0)
        continue;
      try {
        std::string shortForm, sha256;
        rfb::SSecurityRSAAES::keyFingerprints(&shortForm, &sha256);
        vlog.info(_("The server's RSA-AES key, as viewers show it: "
                      "fingerprint %s, %s"), shortForm.c_str(),
                    sha256.c_str());
      } catch (std::exception& ex) {
        vlog.error(_("The server's RSA-AES key can't be read: %s"),
                   ex.what());
      }
      break;
    }
#endif
    // The access modes, and the agent that asks the local user
    std::unique_ptr<HeraldAccess> access;
    if (HeraldAccess::enabled()) {
      access.reset(new HeraldAccess(&server));
      desktop.setAccess(access.get());
    }
    // The desktop outlives it: the server may still report connections
    // closing while it goes
    struct Detach {
      XDesktop& d;
      ~Detach() { d.setAccess(nullptr); }
    } detach{desktop};

    FileTcpFilter fileTcpFilter(hostsFile);

    if (createSystemdListeners(&listeners) > 0) {
      // When systemd is in charge of listeners, do not listen to anything else
      vlog.info(_("Listening for VNC connections on systemd sockets"));
    }

    if (rfbunixpath.getValueStr()[0] != '\0') {
      listeners.push_back(new network::UnixListener(rfbunixpath, rfbunixmode));
      vlog.info(_("Listening for VNC connections on %s (mode %04o)"),
                (const char*)rfbunixpath, (int)rfbunixmode);
    }

    if ((int)rfbport != -1) {
      std::list<network::SocketListener*> tcp_listeners;
      const char *addr = interface;

      if (strcasecmp(addr, "all") == 0)
        addr = nullptr;
      if (localhostOnly)
        createLocalTcpListeners(&tcp_listeners, (int)rfbport);
      else
        createTcpListeners(&tcp_listeners, addr, (int)rfbport);

      if (!tcp_listeners.empty()) {
        listeners.splice (listeners.end(), tcp_listeners);
        if (localhostOnly)
          vlog.info(_("Listening for VNC connections on local "
                      "interfaces, port %d"), (int)rfbport);
        else
          vlog.info(_("Listening for VNC connections on interface %s, "
                      "port %d"),
                    (const char*)interface, (int)rfbport);
      }

      if (strlen(hostsFile) != 0)
        for (network::SocketListener* listener : listeners)
          listener->setFilter(&fileTcpFilter);
    }

    if (listeners.empty()) {
      vlog.error(_("No path or port configured for incoming "
                   "connections"));
      return -1;
    }

    PollingScheduler sched((int)pollingCycle, (int)maxProcessorUsage);

    while (!caughtSignal) {
      int wait_ms, nextTimeout;
      // poll(), not select(): a descriptor of FD_SETSIZE (1024) or more
      // would be written past an fd_set
      std::vector<struct pollfd> pfds;
      std::map<int, short> ready;
      std::list<network::Socket*> sockets;
      std::list<network::Socket*>::iterator i;

      auto want = [&pfds](int fd, short events) {
        pfds.push_back({fd, events, 0});
      };
      // Readable also when closed or failed, as select() would say
      auto readable = [&ready](int fd) {
        return (ready[fd] & (POLLIN | POLLHUP | POLLERR)) != 0;
      };
      auto writable = [&ready](int fd) {
        return (ready[fd] & (POLLOUT | POLLHUP | POLLERR)) != 0;
      };

      // Process any incoming X events
      TXWindow::handleXEvents(dpy);

      want(ConnectionNumber(dpy), POLLIN);
      // A listener resting after running out of resources still has the
      // connection waiting, so poll() would return at once
      int pause_ms = -1;
      for (network::SocketListener* listener : listeners) {
        int left = listener->pauseRemaining();
        if (left) {
          if (pause_ms < 0 || left < pause_ms)
            pause_ms = left;
          continue;
        }
        want(listener->getFd(), POLLIN);
      }

      if (access && access->fd() >= 0)
        want(access->fd(), access->wantsWrite() ? (POLLIN | POLLOUT)
                                                 : POLLIN);

      server.getSockets(&sockets);
      int clients_connected = 0;
      for (i = sockets.begin(); i != sockets.end(); i++) {
        if ((*i)->isShutdownRead()) {
          server.removeSocket(*i);
          delete (*i);
          continue;
        }

        want((*i)->getFd(),
             (*i)->outStream().hasBufferedData() ? (POLLIN | POLLOUT)
                                                 : POLLIN);

        clients_connected++;
      }

      if (!clients_connected)
        sched.reset();

      wait_ms = -1;

      if (sched.isRunning()) {
        wait_ms = sched.millisRemaining();
        if (wait_ms > 500) {
          wait_ms = 500;
        }
      }

      // The agent, the prompts' countdowns and the access timers
      if (access) {
        int ms = access->service();
        if (wait_ms == -1 || ms < wait_ms)
          wait_ms = ms;
      }

      // Trigger timers and check when the next will expire
      nextTimeout = core::Timer::checkTimeouts();
      if (nextTimeout >= 0 && (wait_ms == -1 || nextTimeout < wait_ms))
        wait_ms = nextTimeout;
      if (pause_ms >= 0 && (wait_ms == -1 || pause_ms < wait_ms))
        wait_ms = pause_ms;

      // Do the wait...
      sched.sleepStarted();
      int n = poll(pfds.data(), pfds.size(), wait_ms);
      sched.sleepFinished();

      if (n < 0) {
        if (errno == EINTR) {
          vlog.debug("Interrupted poll() system call");
          continue;
        } else {
          throw core::socket_error("poll", errno);
        }
      }
      for (const struct pollfd& p : pfds)
        ready[p.fd] |= p.revents;

      // Accept new VNC connections
      for (network::SocketListener* listener : listeners) {
        if (readable(listener->getFd())) {
          bool refused;
          // A failure must not end the server
          network::Socket* sock = listener->tryAccept(&refused);
          if (sock) {
            if (!server.addSocket(sock))
              delete sock;
          } else if (refused) {
            vlog.info(_("Client connection rejected"));
          }
        }
      }

      if (access && access->fd() >= 0) {
        int afd = access->fd();
        if (writable(afd))
          access->handleWrite();
        if (access->fd() == afd && readable(afd))
          access->handleRead();
      }

      core::Timer::checkTimeouts();

      // Client list could have been changed.
      server.getSockets(&sockets);

      // Nothing more to do if there are no client connections.
      if (sockets.empty())
        continue;

      // Process events on existing VNC connections
      for (i = sockets.begin(); i != sockets.end(); i++) {
        if (readable((*i)->getFd()))
          server.processSocketReadEvent(*i);
        if (writable((*i)->getFd()))
          server.processSocketWriteEvent(*i);
      }

      if (desktop.isRunning() && sched.goodTimeToPoll()) {
        sched.newPass();
        desktop.poll();
      }
    }

  } catch (std::exception& e) {
    vlog.error("%s", e.what());
    return 1;
  }

  TXWindow::handleXEvents(dpy);

  // Run listener destructors; remove UNIX sockets etc
  for (network::SocketListener* listener : listeners)
    delete listener;

  vlog.info(_("Terminated"));
  return 0;
}
