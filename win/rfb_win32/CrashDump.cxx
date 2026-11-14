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

// -=- CrashDump.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exception>

#include <windows.h>
#include <dbghelp.h>

#include <rfb_win32/CrashDump.h>

// NB: Everything here runs in a process that has just crashed, so it
//     sticks to fixed buffers and plain Win32 calls.

static char dumpDir[MAX_PATH];
static char dumpPrefix[64];
static unsigned dumpKeep;
static LONG dumping;

typedef BOOL (WINAPI *MiniDumpWriteDump_proto)(
  HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
  PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION,
  PMINIDUMP_CALLBACK_INFORMATION);

static int compareNames(const void* a, const void* b)
{
  return strcmp((const char*)a, (const char*)b);
}

// Delete all but the newest dumps. The names sort by time.
static void pruneDumps()
{
  static char names[64][MAX_PATH];
  char pattern[MAX_PATH];
  char path[MAX_PATH];
  WIN32_FIND_DATA fd;
  HANDLE find;
  unsigned count, i;

  snprintf(pattern, sizeof(pattern), "%s\\%s-*.dmp", dumpDir, dumpPrefix);
  find = FindFirstFile(pattern, &fd);
  if (find == INVALID_HANDLE_VALUE)
    return;

  count = 0;
  do {
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
      continue;
    if (count < sizeof(names)/sizeof(names[0]))
      snprintf(names[count++], MAX_PATH, "%s", fd.cFileName);
  } while (FindNextFile(find, &fd));
  FindClose(find);

  if (count <= dumpKeep)
    return;

  qsort(names, count, MAX_PATH, compareNames);
  for (i = 0; i < count - dumpKeep; i++) {
    snprintf(path, sizeof(path), "%s\\%s", dumpDir, names[i]);
    DeleteFile(path);
  }
}

static void writeDump(EXCEPTION_POINTERS* info)
{
  HMODULE dbghelp;
  MiniDumpWriteDump_proto writeDumpFn;
  MINIDUMP_EXCEPTION_INFORMATION mei;
  SYSTEMTIME now;
  char path[MAX_PATH];
  HANDLE file;

  // Only the first crashing thread gets to write a dump
  if (InterlockedExchange(&dumping, 1) != 0)
    return;
  if (dumpDir[0] == '\0')
    return;

  dbghelp = LoadLibraryEx("dbghelp.dll", nullptr,
                          LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (dbghelp == nullptr)
    return;
  writeDumpFn = (MiniDumpWriteDump_proto)(void*)
    GetProcAddress(dbghelp, "MiniDumpWriteDump");
  if (writeDumpFn == nullptr)
    return;

  GetLocalTime(&now);
  snprintf(path, sizeof(path),
           "%s\\%s-%04u%02u%02u-%02u%02u%02u-%lu.dmp",
           dumpDir, dumpPrefix, now.wYear, now.wMonth, now.wDay,
           now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId());

  file = CreateFile(path, GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE)
    return;

  mei.ThreadId = GetCurrentThreadId();
  mei.ExceptionPointers = info;
  mei.ClientPointers = FALSE;

  writeDumpFn(GetCurrentProcess(), GetCurrentProcessId(), file,
              (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo),
              info ? &mei : nullptr, nullptr, nullptr);
  CloseHandle(file);

  pruneDumps();
}

static LONG WINAPI unhandledException(EXCEPTION_POINTERS* info)
{
  writeDump(info);
  // Let Windows report the crash as usual
  return EXCEPTION_CONTINUE_SEARCH;
}

static void terminateHandler()
{
  writeDump(nullptr);
  abort();
}

void rfb::win32::installCrashHandler(const char* dir, const char* prefix,
                                     unsigned keep)
{
  if ((dir == nullptr) || (dir[0] == '\0'))
    return;
  if ((strlen(dir) >= sizeof(dumpDir)) ||
      (strlen(prefix) >= sizeof(dumpPrefix)))
    return;

  strcpy(dumpDir, dir);
  strcpy(dumpPrefix, prefix);
  dumpKeep = keep;

  SetUnhandledExceptionFilter(unhandledException);
  std::set_terminate(terminateHandler);
}
