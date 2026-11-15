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

// -=- DataDir.h

// The folder where a program keeps its log files and crash dumps.

#ifndef __RFB_WIN32_DATADIR_H__
#define __RFB_WIN32_DATADIR_H__

#include <string>

namespace rfb {

  namespace win32 {

    // isLocalSystem() returns true if this process runs as LocalSystem.
    bool isLocalSystem();

    // getDataDir() returns the folder <base>\<name>, creating it if
    // needed, or an empty string if it can't be used.
    //   When running as LocalSystem, <base> is %ProgramData%. The folder
    //   gets a protected DACL that only lets SYSTEM and Administrators
    //   write to it, and an existing folder is only accepted if it is
    //   not a reparse point and is owned by SYSTEM or Administrators.
    //   Otherwise, <base> is the user's %LOCALAPPDATA%.
    std::string getDataDir(const char* name);

    // getDataSubDir() returns <dir>\<sub>, creating it if needed (it
    // inherits the DACL of <dir>), or an empty string on failure.
    //   With adminsOnly, as LocalSystem, only SYSTEM and Administrators
    //   get in, whatever <dir> allows, and an existing folder is checked
    //   and set as getDataDir() does.
    std::string getDataSubDir(const std::string& dir, const char* sub,
                              bool adminsOnly=false);

  };

};

#endif
