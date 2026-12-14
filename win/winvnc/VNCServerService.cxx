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

// -=- WinVNC Version 4.0 Service-Mode implementation

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "VNCServerService.h"
#include "InstallCheck.h"
#include "Policy.h"
#include "SettingsKey.h"

#include <core/LogWriter.h>
#include <core/i18n.h>
#include <core/string.h>

#include <rfb_win32/TsSessions.h>
#include <rfb_win32/ModuleFileName.h>

#include <rfb_win32/Service.h>

#include <windows.h>
#include <wtsapi32.h>

using namespace winvnc;
using namespace core;
using namespace rfb;
using namespace win32;

static LogWriter vlog("VNCServerService");

const char* winvnc::VNCServerService::Name = "HeraldVNC";

// SendSAS is not available until Windows 7, and missing from MinGW
static HMODULE sasLibrary = nullptr;
typedef void (WINAPI *SendSAS_proto)(BOOL AsUser);
static SendSAS_proto _SendSAS = nullptr;

VNCServerService::VNCServerService()
  : Service(Name)
  , stopServiceEvent(CreateEvent(nullptr, FALSE, FALSE, nullptr))
  , sessionEvent(createServiceEvent("Global\\SessionEventHeraldVNC"))
  , sessionEventCad(createServiceEvent("Global\\SessionEventHeraldVNCCad")) {
  if (sasLibrary == nullptr) {
    sasLibrary = LoadLibraryEx("sas.dll", nullptr,
                               LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (sasLibrary != nullptr)
      _SendSAS = (SendSAS_proto)(void*)GetProcAddress(sasLibrary, "SendSAS");
  }
  // - Set the service-mode logging defaults
  //   These will be overridden by the Log option in the
  //   registry, if present.
  logParams.setParam("*:EventLog:0,Connections:EventLog:100");
}


//////////////////////////////////////////////////////////////////////////////

// The service's own token (SYSTEM), moved to the console session. Not
// a copy of some process's token there: anyone can run a program with
// that process's name.
BOOL GetSessionUserTokenWin(OUT LPHANDLE lphUserToken)
{
    HANDLE self;
    ConsoleSessionId ID_session;
    DWORD session = ID_session.id;

    *lphUserToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(),
                          TOKEN_DUPLICATE | TOKEN_QUERY, &self))
        return FALSE;
    BOOL bResult = DuplicateTokenEx(self, MAXIMUM_ALLOWED, nullptr,
                                    SecurityImpersonation, TokenPrimary,
                                    lphUserToken);
    CloseHandle(self);
    if (!bResult)
        return FALSE;
    if (!SetTokenInformation(*lphUserToken, TokenSessionId, &session,
                             sizeof(session))) {
        DWORD err = GetLastError();
        CloseHandle(*lphUserToken);
        *lphUserToken = nullptr;
        SetLastError(err);
        return FALSE;
    }
    return TRUE;
}

// Whether only administrators can change the server's folder and files,
// as they must before it runs as SYSTEM from there. Says why not in the
// Event Log.
static bool installIsSafe()
{
    ModuleFileName filename;
    std::string problem;

    if (install::checkInstallFolder(filename.buf, &problem))
        return true;
    rfb::win32::reportEvent(VNCServerService::Name, EVENTLOG_ERROR_TYPE,
      "Service",
      format(_("The service won't run the server from its folder, because "
               "%s. Only SYSTEM and Administrators may be able to change "
               "it; install it in Program Files."),
             problem.c_str()).c_str());
    return false;
}

// The job the server runs in, and with it whatever it starts (the agent,
// the settings tool): closed when the service process ends, for any reason,
// and then Windows ends them too, so that nothing runs on without the
// service. Made once; null if it can't be (then the server runs as before,
// which is said in the Event Log once).
static HANDLE serverJob()
{
  static HANDLE job = nullptr;
  static bool tried = false;

  if (tried)
    return job;
  tried = true;

  job = CreateJobObject(nullptr, nullptr);
  if (job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                                 &limits, sizeof(limits))) {
      CloseHandle(job);
      job = nullptr;
    }
  }
  if (!job)
    rfb::win32::reportEvent(VNCServerService::Name, EVENTLOG_WARNING_TYPE,
      "Service",
      format(_("The server can't be tied to the service (job object: "
               "error %lu): if the service stops unexpectedly, the server "
               "may keep running"), GetLastError()).c_str());
  return job;
}

//////////////////////////////////////////////////////////////////////////////
// START the app as system
HANDLE LaunchProcessWin(DWORD /*dwSessionId*/)
{
    HANDLE hProcess = nullptr;
    HANDLE hToken = nullptr;
    if (GetSessionUserTokenWin(&hToken))
    {
        ModuleFileName filename;
        std::string cmdLine;
        cmdLine = format("\"%s\" -noconsole -service_run", filename.buf);
        STARTUPINFO si;
        ZeroMemory(&si, sizeof si);
        si.cb = sizeof si;
        // The service's own window station isn't the session's
        si.lpDesktop = (char*)"winsta0\\default";
        si.dwFlags = STARTF_USESHOWWINDOW;
        PROCESS_INFORMATION	pi;
        HANDLE job = serverJob();
        // No handles inherited; suspended until it is in the job, so that
        // nothing it starts can escape it
        if (CreateProcessAsUser(hToken, nullptr, (char*)cmdLine.c_str(),
                                nullptr, nullptr, FALSE,
                                DETACHED_PROCESS | CREATE_SUSPENDED,
                                nullptr, nullptr, &si, &pi))
        {
            if (job && !AssignProcessToJobObject(job, pi.hProcess))
                vlog.error(_("The server process could not be put in the "
                             "service's job: %lu"), GetLastError());
            ResumeThread(pi.hThread);
            CloseHandle(pi.hThread);
            hProcess = pi.hProcess;
        }
        CloseHandle(hToken);
    }
    return hProcess;
}

DWORD VNCServerService::serviceMain(int /*argc*/, char* /*argv*/ [])
{
    ConsoleSessionId OlddwSessionId;

    HANDLE hProcess = nullptr;
    bool launchFailed = false;
    //We use this event to notify the program that the session has changed
    //The program need to end so the service can restart the program in the correct session
    //wait_for_existing_process();
    HANDLE testevent[2] = { stopServiceEvent, sessionEventCad };

    // Events someone else made could stop the server or raise the
    // secure attention screen whenever they liked
    if (!sessionEvent.h || !sessionEventCad.h) {
      rfb::win32::reportEvent(Name, EVENTLOG_ERROR_TYPE, "Service",
        _("The service's events can't be trusted (someone else has "
          "created them), so it won't run"));
      return ERROR_ALREADY_EXISTS;
    }

    // The settings hold the password: whoever wrote them, only
    // administrators may read them. If they can't be made so and there is
    // a password in them, it would be anyone's.
    if (!lockServiceSettings()) {
      if (serviceSettingsHavePassword()) {
        rfb::win32::reportEvent(Name, EVENTLOG_ERROR_TYPE, "Service",
          _("The service's settings (HKLM\\SOFTWARE\\HeraldVNC\\Server) "
            "hold a password and can't be made readable by administrators "
            "only, so it won't run"));
        return ERROR_ACCESS_DENIED;
      }
      rfb::win32::reportEvent(Name, EVENTLOG_WARNING_TYPE, "Service",
        _("The service's settings (HKLM\\SOFTWARE\\HeraldVNC\\Server) "
          "can't be made readable by administrators only"));
    }

    if (!installIsSafe())
      return ERROR_ACCESS_DENIED;

    setStatus(SERVICE_RUNNING);
    while (status.dwCurrentState == SERVICE_RUNNING)
    {
        DWORD dwEvent = WaitForMultipleObjects(2, testevent, FALSE, 1000);
        switch (dwEvent) 
        { 
        //stopServiceEvent, exit while loop
        case WAIT_OBJECT_0 + 0: 
            setStatus(SERVICE_STOP_PENDING);
            break; 

        //cad request
        case WAIT_OBJECT_0 + 1:
            if (_SendSAS != nullptr)
                _SendSAS(FALSE);
            break; 

        case WAIT_TIMEOUT:
            {
                ConsoleSessionId dwSessionId;
                if (OlddwSessionId.id != dwSessionId.id)
                {
                    OlddwSessionId.id = dwSessionId.id;
                    SetEvent(sessionEvent);
                }
                DWORD dwExitCode = 0;
                if (hProcess != nullptr &&
                    GetExitCodeProcess(hProcess, &dwExitCode) &&
                    dwExitCode != STILL_ACTIVE)
                {
                    // A crash leaves the exception code as the exit code
                    if (dwExitCode != 0)
                        vlog.error(_("Server process exited with code 0x%lx, restarting it"),
                                   dwExitCode);
                    CloseHandle(hProcess);
                    hProcess = nullptr;
                }
                if (hProcess == nullptr)
                {
                    // Again each time: the folder may have changed
                    if (!installIsSafe()) {
                        setStatus(SERVICE_STOP_PENDING);
                        break;
                    }
                    hProcess = LaunchProcessWin(dwSessionId.id);
                    // Report a failure once, not every second
                    if (hProcess == nullptr && !launchFailed)
                        vlog.error(_("Unable to start the server process: %lu"),
                                   GetLastError());
                    launchFailed = (hProcess == nullptr);
                }
            }
            break;
        }
    }

    SetEvent(sessionEvent);

    if (hProcess)
    {
        WaitForSingleObject(hProcess, 15000);
        CloseHandle(hProcess);
    }
    return 0;
}

void VNCServerService::stop() {
  SetEvent(stopServiceEvent);
  SetEvent(sessionEvent);
}
