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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <gtest/gtest.h>

#include "fltk/wrap.h"

TEST(FltkWrap, shortLinesStay)
{
  EXPECT_EQ(fltk_wrap("Hello there", 60), "Hello there");
  EXPECT_EQ(fltk_wrap("One\n\nTwo", 60), "One\n\nTwo");
  EXPECT_EQ(fltk_wrap("", 60), "");
}

TEST(FltkWrap, breaksAtSpaces)
{
  EXPECT_EQ(fltk_wrap("aaa bbb ccc ddd", 7), "aaa bbb\nccc ddd");
  EXPECT_EQ(fltk_wrap("aaa bbb ccc", 8), "aaa bbb\nccc");
}

TEST(FltkWrap, keepsNewlines)
{
  EXPECT_EQ(fltk_wrap("aaa bbb\nccc ddd eee", 7),
            "aaa bbb\nccc ddd\neee");
  EXPECT_EQ(fltk_wrap("aaa\n", 7), "aaa\n");
}

TEST(FltkWrap, longWordOnItsOwnLine)
{
  EXPECT_EQ(fltk_wrap("see /a/very/long/path for it", 8),
            "see\n/a/very/long/path\nfor it");
}

TEST(FltkWrap, noLineLongerThanWidthUnlessOneWord)
{
  std::string text = "Without encryption, or with anonymous TLS, anyone on "
                     "the network path can read the session or pretend to "
                     "be the server, and VNC passwords can be worked out "
                     "from what they see.";
  std::string out = fltk_wrap(text, 60);
  size_t start = 0;
  while (start < out.size()) {
    size_t end = out.find('\n', start);
    if (end == std::string::npos)
      end = out.size();
    EXPECT_LE(end - start, 60u);
    start = end + 1;
  }
  // Nothing lost but spaces turned into line breaks
  for (char& c : out)
    if (c == '\n')
      c = ' ';
  EXPECT_EQ(out, text);
}
