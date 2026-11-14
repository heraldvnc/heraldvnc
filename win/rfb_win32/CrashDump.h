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

// -=- CrashDump.h

// Writes a minidump when the process crashes, either from an unhandled
// exception or from std::terminate().

#ifndef __RFB_WIN32_CRASHDUMP_H__
#define __RFB_WIN32_CRASHDUMP_H__

namespace rfb {

  namespace win32 {

    // installCrashHandler() makes a crash write <dir>\<prefix>-<time>-<pid>.dmp
    // and then delete the oldest such dumps beyond the newest <keep>.
    // The crash is still reported to Windows as before afterwards.
    void installCrashHandler(const char* dir, const char* prefix,
                             unsigned keep);

  };

};

#endif
