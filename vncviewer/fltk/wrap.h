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

#ifndef __FLTK_WRAP_H__
#define __FLTK_WRAP_H__

#include <string>

/* Breaks long lines at spaces, so a message box stays a sensible width
   (fl_choice() and friends never wrap). Lines already shorter stay as
   they are; a word longer than width (a path, a fingerprint) gets a
   line of its own. Counts bytes, which is close enough for UTF-8 text. */
static inline std::string fltk_wrap(const std::string& in,
                                    size_t width = 60)
{
    std::string out;
    size_t lineStart = 0;

    while (lineStart <= in.size()) {
        size_t lineEnd = in.find('\n', lineStart);
        if (lineEnd == std::string::npos)
            lineEnd = in.size();

        size_t pos = lineStart;
        size_t used = 0;
        while (pos < lineEnd) {
            size_t wordEnd = in.find(' ', pos);
            if (wordEnd == std::string::npos || wordEnd > lineEnd)
                wordEnd = lineEnd;
            size_t len = wordEnd - pos;
            if (used > 0 && used + 1 + len > width) {
                out.append(1, '\n');
                used = 0;
            } else if (used > 0) {
                out.append(1, ' ');
                used++;
            }
            out.append(in, pos, len);
            used += len;
            pos = wordEnd + 1;
        }

        if (lineEnd == in.size())
            break;
        out.append(1, '\n');
        lineStart = lineEnd + 1;
    }

    return out;
}

#endif
