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

// -=- heraldvnc-setup.cxx
//
// The same commands as heraldvnc-config's -apply, -export and -hash, but as
// a console program: it waits in a command prompt, takes the password from a
// pipe or asks for it without showing it, and its exit code says how it
// went (herald::setup::ExitCode, 0 for success). For IT and scripts; the
// installer uses it too.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>

#include "WinSetup.h"

int main(int argc, char** argv)
{
  int exitCode = 0;
  if (hvsetup::runSetupCommand(argc, argv, &exitCode))
    return exitCode;
  fprintf(stderr,
    "Usage:\n"
    "  heraldvnc-setup -apply [/CONFIG=file] [/Part=machine|user|both] "
    "[/Profile=locked|standard|legacy] [/Key=value ...]\n"
    "  heraldvnc-setup -export [-user] [file]\n"
    "  heraldvnc-setup -hash      (asks for the password, or reads it from "
    "standard input)\n");
  return 101;
}
