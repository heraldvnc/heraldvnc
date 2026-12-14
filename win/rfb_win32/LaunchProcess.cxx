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

// -=- LaunchProcess.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <core/Exception.h>

#include <rfb_win32/LaunchProcess.h>
#include <rfb_win32/ModuleFileName.h>
#include <rfb_win32/Win32Util.h>

#include <stdio.h>

#include <userenv.h>

using namespace rfb;
using namespace win32;


LaunchProcess::LaunchProcess(const char* exeName_, const char* params_)
: waitForIdle(true), security(nullptr), suspended(false),
  exeName(exeName_), params(params_) {
  memset(&procInfo, 0, sizeof(procInfo));
}

LaunchProcess::~LaunchProcess() {
  // Not out of a destructor: that would end the process
  try {
    await();
  } catch (std::exception&) {
  }
}


void LaunchProcess::start(HANDLE userToken, bool createConsole) {
  if (procInfo.hProcess && (WaitForSingleObject(procInfo.hProcess, 0) != WAIT_OBJECT_0))
    return;
  await();
  returnCode = STILL_ACTIVE;

  DWORD size;
  char desktopName[256];
  char buf[256];
  if (desktop.empty()) {
    HDESK current = GetThreadDesktop(GetCurrentThreadId());
    if (!GetUserObjectInformation(current, UOI_NAME, buf, 256, &size))
      throw core::win32_error("Unable to launch process", GetLastError());
    snprintf(desktopName, 256, "WinSta0\\%s", buf);
  } else {
    snprintf(desktopName, 256, "%s", desktop.c_str());
  }

  // - Create storage for the process startup information
  STARTUPINFOEX sinfoEx;
  STARTUPINFO& sinfo = sinfoEx.StartupInfo;
  std::vector<char> attributes;
  memset(&sinfoEx, 0, sizeof(sinfoEx));
  sinfo.cb = sizeof(sinfo);
  sinfo.lpDesktop = desktopName;

  // - Inherit exactly the handles asked for
  DWORD extraFlags = 0;
  BOOL inherit = FALSE;
  if (!inheritHandles.empty()) {
    SIZE_T attrSize = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    attributes.resize(attrSize);
    sinfoEx.lpAttributeList =
      (LPPROC_THREAD_ATTRIBUTE_LIST)attributes.data();
    if (!InitializeProcThreadAttributeList(sinfoEx.lpAttributeList, 1, 0,
                                           &attrSize) ||
        !UpdateProcThreadAttribute(sinfoEx.lpAttributeList, 0,
                                   PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   inheritHandles.data(),
                                   inheritHandles.size() * sizeof(HANDLE),
                                   nullptr, nullptr))
      throw core::win32_error("Unable to launch process", GetLastError());
    sinfo.cb = sizeof(sinfoEx);
    extraFlags = EXTENDED_STARTUPINFO_PRESENT;
    inherit = TRUE;
  }

  // - Concoct a suitable command-line
  std::string exePath;
  if (exeName.find('\\') == std::string::npos) {
    ModuleFileName filename;
    std::string path(filename.buf);
    if (path.rfind('\\') != std::string::npos)
      path.resize(path.rfind('\\'));
    exePath = path + '\\' + exeName;
  } else {
    exePath = exeName;
  }

  // - Start the process
  // Note: We specify the exe's precise path in the ApplicationName parameter,
  //       AND include the name as the first part of the CommandLine parameter,
  //       because CreateProcess doesn't make ApplicationName argv[0] in C programs.
  std::string cmdLine;
  cmdLine = (std::string)"\"" + exeName + "\" " + params;
  if (!extraParams.empty())
    cmdLine += " " + extraParams;
  DWORD flags = createConsole ? CREATE_NEW_CONSOLE : CREATE_NO_WINDOW;
  if (suspended)
    flags |= CREATE_SUSPENDED;
  BOOL success;
  if (userToken != INVALID_HANDLE_VALUE) {
    // The child must get the user's environment, not ours
    void* env = nullptr;
    if (!CreateEnvironmentBlock(&env, userToken, FALSE))
      throw core::win32_error("Unable to create environment", GetLastError());
    success = CreateProcessAsUser(userToken, exePath.c_str(),
                                  (char*)cmdLine.c_str(),
                                  security, security, inherit,
                                  flags | extraFlags |
                                  CREATE_UNICODE_ENVIRONMENT,
                                  env, nullptr, &sinfo, &procInfo);
    DWORD err = GetLastError();
    DestroyEnvironmentBlock(env);
    SetLastError(err);
  } else {
    success = CreateProcess(exePath.c_str(), (char*)cmdLine.c_str(),
                            security, security, inherit,
                            flags | extraFlags, nullptr, nullptr,
                            &sinfo, &procInfo);
  }
  DWORD launchError = GetLastError();
  if (sinfoEx.lpAttributeList)
    DeleteProcThreadAttributeList(sinfoEx.lpAttributeList);
  if (!success)
    throw core::win32_error("Unable to launch process", launchError);

  // Wait for it to finish initialising
  if (waitForIdle && !suspended)
    WaitForInputIdle(procInfo.hProcess, 15000);
}

void LaunchProcess::detach()
{
  if (!procInfo.hProcess)
    return;
  CloseHandle(procInfo.hProcess);
  CloseHandle(procInfo.hThread);
  memset(&procInfo, 0, sizeof(procInfo));
}

bool LaunchProcess::await(DWORD timeoutMs) {
  if (!procInfo.hProcess)
    return true;
  DWORD result = WaitForSingleObject(procInfo.hProcess, timeoutMs);
  if (result == WAIT_OBJECT_0) {
    GetExitCodeProcess(procInfo.hProcess, &returnCode);
    detach();
    return true;
  } else if (result == WAIT_FAILED) {
    throw core::win32_error("await() failed", GetLastError());
  }
  return false;
}
