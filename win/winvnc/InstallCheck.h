/* Copyright 2026 Mike Brady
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

// -=- InstallCheck.h
//
// The service starts heraldvnc-server.exe as SYSTEM from the folder it was
// registered from, and that process loads the DLLs next to it (wm_hooks.dll
// into every program in the session). If anyone but the administrators
// can change that folder, its files, or a folder above it, they can run
// code as SYSTEM. So before starting anything, the service looks.

#ifndef __WINVNC_INSTALL_CHECK_H__
#define __WINVNC_INSTALL_CHECK_H__

#include <windows.h>

#include <string>

namespace winvnc {

  namespace install {

    // What the security descriptor belongs to, which decides what counts
    // as a change:
    //   Folder:   the program's folder. Nothing may be added, removed,
    //             renamed or written in it.
    //   File:     a program or DLL in it. It may not be written, removed
    //             or renamed.
    //   Ancestor: a folder above it. Others may add folders to it (the
    //             root of C: lets anyone), but not remove or rename what's
    //             in it, nor it.
    enum class Kind { Folder, File, Ancestor };

    // Whether only SYSTEM, Administrators and TrustedInstaller can change
    // the object, given its owner and DACL. If not, who (a SID string, or
    // a short reason) may.
    bool onlyAdminsCanChange(PSECURITY_DESCRIPTOR sd, Kind kind,
                             std::string* who);

    // Checks the folder of exePath, the .exe and .dll files in it, and the
    // folders above it up to the drive. False, with a sentence for the
    // log saying what's wrong, if any of them could be changed by someone
    // other than the administrators.
    bool checkInstallFolder(const std::string& exePath,
                            std::string* problem);

  }

}

#endif
