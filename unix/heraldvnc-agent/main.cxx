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

// heraldvnc-agent --channel FD
//
// Started by x0vncserver with one end of a socketpair; it asks the local
// user about remote users and says whether the screen is locked. It runs
// as the same user as the server and does nothing without the channel.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <QApplication>
#if QT_VERSION < 0x050000
#include <QTextCodec>
#endif

#include "Agent.h"
#include "Tray.h"

int main(int argc, char** argv)
{
  int fd = -1;

  // Before Qt sees the arguments
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--channel") && i + 1 < argc) {
      char* end;
      long v = strtol(argv[i + 1], &end, 10);
      if (*end == '\0' && v > 2 && v < 65536)
        fd = (int)v;
      i++;
    }
  }
  if (fd < 0) {
    fprintf(stderr, "heraldvnc-agent: started by the HeraldVNC server, with "
                    "--channel FD\n");
    return 2;
  }

  QApplication app(argc, argv);
#if QT_VERSION < 0x050000
  // Qt 4 reads the strings in the source as Latin-1 unless told
  QTextCodec::setCodecForTr(QTextCodec::codecForName("UTF-8"));
  QTextCodec::setCodecForCStrings(QTextCodec::codecForName("UTF-8"));
#endif
  QApplication::setApplicationName("HeraldVNC");
  QApplication::setQuitOnLastWindowClosed(false);
  QApplication::setWindowIcon(heraldIcon(false));

  Agent agent(fd);
  return app.exec();
}
