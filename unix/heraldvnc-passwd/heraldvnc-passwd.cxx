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

// heraldvnc-passwd: makes the hash of a HeraldVNC password (HV-SEC-9),
// for the PasswordHash or ReadOnlyPasswordHash setting of heraldvnc-x0
// and heraldvnc-w0. The password is typed (twice, not shown) or comes on
// standard input; never on the command line, where every user can see it.
// The same as "heraldvnc-config hash" on Windows.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include <stdexcept>
#include <string>

#include <core/i18n.h>
#include <rfb/PasswordHash.h>

static void usage(const char* prog)
{
  fprintf(stderr,
          _("Usage: %s\n"
            "\n"
            "Asks for a password (8 to 255 characters) and prints its hash,\n"
            "for the PasswordHash or ReadOnlyPasswordHash setting. Without\n"
            "a terminal the password is read from standard input.\n"),
          prog);
  exit(2);
}

// One line, without its line ending; false at the end of the input
static bool readLine(const char* prompt, bool terminal, std::string* out)
{
  termios saved, quiet;
  if (terminal) {
    fprintf(stderr, "%s", prompt);
    fflush(stderr);
    tcgetattr(STDIN_FILENO, &saved);
    quiet = saved;
    quiet.c_lflag &= ~ECHO;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &quiet);
  }
  out->clear();
  int c;
  bool got = false;
  while ((c = getchar()) != EOF) {
    got = true;
    if (c == '\n')
      break;
    // Longer than any password can be: stop growing
    if (out->size() <= rfb::MaxHeraldPasswordLength)
      out->push_back((char)c);
  }
  if (!out->empty() && out->back() == '\r')
    out->pop_back();
  if (terminal) {
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved);
    fprintf(stderr, "\n");
  }
  return got;
}

int main(int argc, char** argv)
{
  const char* prog = strrchr(argv[0], '/') ? strrchr(argv[0], '/') + 1 :
                                            argv[0];
  if (argc > 1)
    usage(prog);

  bool terminal = isatty(STDIN_FILENO);
  std::string pw, again;
  if (!readLine(_("Password: "), terminal, &pw)) {
    fprintf(stderr, _("%s: no password given\n"), prog);
    return 1;
  }
  if (terminal) {
    readLine(_("Again: "), terminal, &again);
    if (again != pw) {
      fprintf(stderr, _("%s: the two passwords differ\n"), prog);
      return 1;
    }
  }
  if (pw.size() < 8 || pw.size() > rfb::MaxHeraldPasswordLength) {
    fprintf(stderr, _("%s: the password must be 8 to 255 characters\n"),
            prog);
    return 1;
  }

  try {
    printf("%s\n", rfb::makePasswordHash(pw.c_str()).c_str());
  } catch (std::exception& e) {
    fprintf(stderr, "%s: %s\n", prog, e.what());
    return 1;
  }
  return 0;
}
