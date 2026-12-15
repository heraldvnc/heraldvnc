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

// -=- VNC server 4.0 for Windows (WinVNC4)

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>

#include <winsock2.h>
#include <windows.h>
#include <lm.h>

#include "Agent.h"
#include "AgentPipe.h"
#include "VNCServerWin32.h"
#include "VNCServerService.h"
#include "InstallCheck.h"
#include "SettingsKey.h"
#include "AddNewClientDialog.h"

#include <core/Logger_file.h>
#include <core/Logger_stdio.h>
#include <core/LogWriter.h>
#include <core/i18n.h>
#include <core/string.h>

#ifdef HAVE_NETTLE
#include <rfb/SSecurityRSAAES.h>
#endif
#include <rfb_win32/AboutDialog.h>
#include <rfb_win32/CrashDump.h>
#include <rfb_win32/DataDir.h>
#include <rfb_win32/ModuleFileName.h>
#include <rfb_win32/MsgBox.h>

#include <network/TcpSocket.h>

using namespace winvnc;
using namespace core;
using namespace rfb;
using namespace win32;

static LogWriter vlog("main");

const char* rfb::win32::AppName = "HeraldVNC Server";


extern bool runAsService;
static bool runServer = true;
static bool close_console = false;
static bool elevatedRelaunch = false;
static bool runAgent = false;
// The agent's end of its private channel, from the service's server
static HANDLE agentChannel = INVALID_HANDLE_VALUE;


// Sends one request to this session's server over the agent pipe
static void sendToServer(agent::MessageWriter& msg) {
  AgentClient pipe(false);
  pipe.connect();
  pipe.send(msg);
}


//
// -=- processParams
//     Read in the command-line parameters and interpret them.
//

static void programInfo() {
  win32::FileVersionInfo inf;
  printf(_("%s - %s, version %s\n"),
    inf.getVerString("ProductName"),
    inf.getVerString("FileDescription"),
    inf.getVerString("FileVersion"));
  printf("Built on %s\n", BUILD_TIMESTAMP);
  printf("%s\n\n", inf.getVerString("LegalCopyright"));
}

static void programUsage() {
  printf(_(
    "Command-line options:\n"
    "  -connect [<host[::port]>]            - Connect an existing WinVNC server to a listening viewer.\n"
    "  -disconnect                          - Disconnect all clients from an existing WinVNC server.\n"
    "  -register <options...>               - Register WinVNC server as a system service.\n"
    "  -unregister                          - Remove WinVNC server from the list of system services.\n"
    "  -start                               - Start the WinVNC server system service.\n"
    "  -stop                                - Stop the WinVNC server system service.\n"
    "  -status                              - Query the WinVNC service status.\n"
    "  -help                                - Provide usage information.\n"
    "  -noconsole                           - Run without a console (i.e. no stderr/stdout)\n"
    "  <setting>=<value>                    - Set the named configuration parameter.\n"
    "    (Parameter values specified on the command-line override those specified by other configuration methods.)\n"));
  printf("\n%s\n", _("Log names:"));
  LogWriter::listLogWriters();
  printf("\n%s\n", _("Log destinations:"));
  Logger::listLoggers();
  printf("\n%s\n", _("Available configuration parameters:"));
  Configuration::listParams(79, 14);
}

static void MsgBoxOrLog(const char* msg, bool isError=false);

// Creates the local group "HeraldVNC Users" if there is none
static void ensureUsersGroup()
{
  LOCALGROUP_INFO_1 info;
  NET_API_STATUS status;

  info.lgrpi1_name = (LPWSTR)L"HeraldVNC Users";
  info.lgrpi1_comment =
    (LPWSTR)L"Members may connect to HeraldVNC with their Windows account";
  status = NetLocalGroupAdd(nullptr, 1, (LPBYTE)&info, nullptr);
  if (status == NERR_Success)
    MsgBoxOrLog(_("Created the local group \"HeraldVNC Users\": its "
                  "members, and Administrators, may connect with their "
                  "Windows account"));
  else if ((status != NERR_GroupExists) && (status != ERROR_ALIAS_EXISTS))
    MsgBoxOrLog(format(_("Unable to create the local group \"HeraldVNC "
                         "Users\": %lu"), (unsigned long)status).c_str(),
                true);
}

static void MsgBoxOrLog(const char* msg, bool isError) {
  if (close_console) {
    MsgBox(nullptr, msg, (isError ? MB_ICONERROR : MB_ICONINFORMATION) | MB_OK);
  } else {
    if (isError) {
      try {
        vlog.error("%s", msg);
#ifdef _DEBUG
        // The stderr logger has shown it already
        return;
#endif
      } catch (...) {
      }
    }
    // Release builds log to the file only: whoever ran the command must
    // see it too
    fprintf(stderr, "%s\n", msg);
  }
}

static void processParams(int argc, char** argv) {
  for (int i=1; i<argc; i++) {
    try {

      if (strcasecmp(argv[i], "-connect") == 0) {
        runServer = false;
        std::string host;
        if (i+1 < argc) {
          host = argv[i+1];
          i++;
        } else {
          AddNewClientDialog ancd;
          if (ancd.showDialog())
            host = ancd.getHostName();
        }
        if (!host.empty()) {
          printf(_("Sending connect request to VNC Server...\n"));
          agent::MessageWriter msg(agent::MsgReverseConnect);
          msg.str(host);
          sendToServer(msg);
        }
      } else if (strcasecmp(argv[i], "-disconnect") == 0) {
        runServer = false;
        printf(_("Sending disconnect request to VNC Server...\n"));
        agent::MessageWriter msg(agent::MsgDisconnectAll);
        sendToServer(msg);
      } else if (strcasecmp(argv[i], "-agent") == 0) {
        // Started by the service's server, as the signed-in user
        runServer = false;
        runAgent = true;
      } else if ((strcasecmp(argv[i], "-channel") == 0) && (i + 1 < argc)) {
        agentChannel = (HANDLE)(uintptr_t)strtoull(argv[++i], nullptr, 16);
      } else if (strcasecmp(argv[i], "-start") == 0) {
        printf(_("Attempting to start service...\n"));
        runServer = false;
        if (rfb::win32::startService(VNCServerService::Name))
          MsgBoxOrLog(_("Started service successfully"));
      } else if (strcasecmp(argv[i], "-stop") == 0) {
        printf(_("Attempting to stop service...\n"));
        runServer = false;
        if (!rfb::win32::isElevated() && !elevatedRelaunch) {
          // Stopping the service needs administrator rights
          DWORD ret = rfb::win32::relaunchElevated("-noconsole -elevated -stop", SW_HIDE);
          if (ret != 0 && ret != ERROR_CANCELLED)
            MsgBoxOrLog(_("Failed to stop service"), true);
          continue;
        }
        if (rfb::win32::stopService(VNCServerService::Name))
          MsgBoxOrLog(_("Stopped service successfully"));
      } else if (strcasecmp(argv[i], "-elevated") == 0) {
        elevatedRelaunch = true;
      } else if (strcasecmp(argv[i], "-status") == 0) {
        printf(_("Querying service status...\n"));
        runServer = false;
        std::string result;
        DWORD state = rfb::win32::getServiceState(VNCServerService::Name);
        result = format(_("The service \"%s\" is in the state: %s"),
                        VNCServerService::Name,
                        rfb::win32::serviceStateName(state));
        MsgBoxOrLog(result.c_str());
      } else if (strcasecmp(argv[i], "-service") == 0) {
        printf(_("Run in service mode\n"));
        runServer = false;
        runAsService = true;

      } else if (strcasecmp(argv[i], "-service_run") == 0) {
        printf(_("Run in service mode\n"));
        runAsService = true;

      } else if (strcasecmp(argv[i], "-register") == 0) {
        printf(_("Attempting to register service...\n"));
        runServer = false;
        int j = i;
        i = argc;

        // It would refuse to start from here; better to know now
        std::string problem;
        if (!install::checkInstallFolder(rfb::win32::ModuleFileName().buf,
                                         &problem))
          MsgBoxOrLog(format(_("Warning: the service won't start from "
                               "this folder, because %s. Install it in "
                               "Program Files."),
                             problem.c_str()).c_str(), true);

        if (rfb::win32::registerService(VNCServerService::Name,
                                        "HeraldVNC Server",
                                        "Provides remote access to this machine via the VNC/RFB protocol.",
                                        argc-(j+1), &argv[j+1])) {
          // The group whose members may log in with their account
          // (D59), next to Administrators
          ensureUsersGroup();
          // Locked from the start, not only once the service runs
          if (!lockServiceSettings())
            MsgBoxOrLog(_("The service's settings can't be made readable "
                          "by administrators only"), true);
          MsgBoxOrLog(_("Registered service successfully"));
        }
      } else if (strcasecmp(argv[i], "-unregister") == 0) {
        printf(_("Attempting to unregister service...\n"));
        runServer = false;
        if (rfb::win32::unregisterService(VNCServerService::Name))
          MsgBoxOrLog(_("Unregistered service successfully"));

      } else if (strcasecmp(argv[i], "-noconsole") == 0) {
        close_console = true;
        vlog.info(_("Closing console"));
        if (!FreeConsole())
          vlog.info(_("Unable to close console: %lu"), GetLastError());

      } else if ((strcasecmp(argv[i], "-help") == 0) ||
        (strcasecmp(argv[i], "--help") == 0) ||
        (strcasecmp(argv[i], "-h") == 0) ||
        (strcasecmp(argv[i], "/?") == 0)) {
        runServer = false;
        programUsage();
        break;

      } else {
        int ret;

        ret = Configuration::handleParamArg(argc, argv, i);
        if (ret > 0) {
          i += ret - 1;
          continue;
        }

        // Nope.  Show them usage and don't run the server
        runServer = false;
        programUsage();
        break;
      }

    } catch (std::exception& e) {
      MsgBoxOrLog(e.what(), true);
    }
  }
}


//
// -=- main
//

// Process-wide hardening that costs nothing at run time. Each policy is
// best effort: one Windows refuses is logged, and the server still runs.
static void applyMitigations() {
  PROCESS_MITIGATION_IMAGE_LOAD_POLICY image = {};
  // No DLLs from network shares or from files marked low integrity, and
  // a DLL that System32 has is taken from there, not from our folder
  image.NoRemoteImages = 1;
  image.NoLowMandatoryLabelImages = 1;
  image.PreferSystem32Images = 1;
  if (!SetProcessMitigationPolicy(ProcessImageLoadPolicy, &image,
                                  sizeof(image)))
    vlog.error(_("Unable to restrict where DLLs are loaded from: %lu"),
               GetLastError());

  PROCESS_MITIGATION_STRICT_HANDLE_CHECK_POLICY handles = {};
  // Using a handle that isn't open is a bug: stop there and write a dump,
  // rather than carry on with whatever the number refers to later
  handles.RaiseExceptionOnInvalidHandleReference = 1;
  handles.HandleExceptionsPermanentlyEnabled = 1;
  if (!SetProcessMitigationPolicy(ProcessStrictHandleCheckPolicy, &handles,
                                  sizeof(handles)))
    vlog.error(_("Unable to enable strict handle checks: %lu"),
               GetLastError());
}

int WINAPI WinMain(HINSTANCE /*inst*/, HINSTANCE /*prevInst*/, char* /*cmdLine*/, int /*cmdShow*/) {
  int result = 0;

  // DLLs come from System32 or this program's folder, never from the
  // current folder or PATH
  SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 |
                           LOAD_LIBRARY_SEARCH_APPLICATION_DIR);

  try {
    // - Find the folder for the log file and crash dumps
    //   (%ProgramData% when running as SYSTEM, else %LOCALAPPDATA%)
    std::string dataDir = rfb::win32::getDataDir("HeraldVNC");
    std::string logFile;
    bool isAgent = false;
    for (int i = 1; i < __argc; i++) {
      if (strcasecmp(__argv[i], "-agent") == 0)
        isAgent = true;
    }
    if (!dataDir.empty()) {
      // The agent shares the user's data folder with a user-mode server
      logFile = dataDir + (isAgent ? "\\HeraldVNC-agent.log" :
                                     "\\HeraldVNC.log");
      rfb::win32::installCrashHandler(
        rfb::win32::getDataSubDir(dataDir, "Dumps", true).c_str(),
        "heraldvnc-server", 5);
#ifdef HAVE_NETTLE
      // The server's own RSA key, for RA2 without an RSAKey setting:
      // the service's for administrators only, like its dumps
      if (!isAgent) {
        std::string keys = rfb::win32::getDataSubDir(dataDir, "Keys", true);
        if (!keys.empty())
          rfb::SSecurityRSAAES::defaultKeyFile = keys + "\\rsa-key.pem";
      }
#endif
    }

    // - Initialise the available loggers
    //freopen("\\\\drupe\\tjr\\WinVNC4.log","ab",stderr);
#ifdef _DEBUG
    // Not for the agent: its console would sit on the user's desktop
    if (!isAgent) {
      AllocConsole();
      freopen("CONIN$", "rb", stdin);
      freopen("CONOUT$", "wb", stdout);
      freopen("CONOUT$", "wb", stderr);
      setbuf(stderr, nullptr);
    }
	initStdIOLoggers();
	initFileLogger(logFile.c_str());
	logParams.setParam(isAgent ? "*:stderr:0" : "*:stderr:100");
#else
    initFileLogger(logFile.c_str());
    // Errors only, until the Log setting says otherwise. Release builds
    // have no stderr logger.
    logParams.setParam("*:file:0");
#endif
    rfb::win32::initEventLogLogger(VNCServerService::Name);

    applyMitigations();

    // - By default, just log errors to stderr
    

    // - Print program details and process the command line
    programInfo();

	int argc = __argc;
	char **argv = __argv;
    processParams(argc, argv);

    if (dataDir.empty())
      vlog.error(_("Unable to use the data folder, so there is no log file "
                   "and no crash dumps"));

    // - Run the server if required
    if (runServer) {
      // Start the network subsystem and run the server
      VNCServerWin32 server;
      result = server.run();
    } else if (runAgent) {
      Agent agent(agentChannel);
      result = agent.run();
    } else if (runAsService) {
      VNCServerService service;
      service.start();
      result = service.getStatus().dwWin32ExitCode;
    }

    vlog.debug("WinVNC service destroyed");
  } catch (std::exception& e) {
    MsgBoxOrLog(e.what(), true);
  }

  vlog.debug("WinVNC process quitting");
  return result;
}
