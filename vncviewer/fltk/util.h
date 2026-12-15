/* Copyright 2011 Pierre Ossman <ossman@cendio.se> for Cendio AB
 * Copyright 2026 Mike Brady
 * 
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 * 
 * The above copyright notice and this permission notice shall be
 * included in all copies or substantial portions of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
 * BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
 * ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef __FLTK_UTIL_H__
#define __FLTK_UTIL_H__

#include <string>

#include <FL/Fl.H>
#include <FL/Fl_Menu_.H>
#include <FL/Fl_Window.H>

#include "wrap.h"

/* Escapes all @ in text as those have special meaning in labels */
static inline std::string fltk_escape(const std::string& in)
{
    std::string out;

    for (char ch : in) {
        if (ch == '@')
            out.append("@@");
        else
            out.append(1, ch);
    }

    return out;
}

/* Filter out unsafe characters for menu entries */
static inline std::string fltk_menu_escape(const std::string& in)
{
    std::string out;

    for (char ch : in) {
        if (ch == '/')
            out.append("\\/");
        else
            out.append(1, ch);
    }

    return out;
}

/* Helper to add menu entries safely */
static inline void fltk_menu_add(Fl_Menu_ *menu, const char *text,
                                 int shortcut, Fl_Callback *cb,
                                 void *data=nullptr, int flags=0)
{
    menu->add(fltk_menu_escape(text).c_str(), shortcut, cb, data, flags);
}

// Places a window in the middle of the work area (the screen without the
// taskbar or panels) of the monitor the pointer is on. Left to itself, FLTK
// puts a window at the pointer (1.4 on Windows does even for a positioned
// window when there are several monitors, unless it also knows the
// window's screen), which can leave its buttons under the taskbar.
static inline void fltk_center(Fl_Window* win)
{
  int mx, my, sx, sy, sw, sh, x, y;

  Fl::get_mouse(mx, my);
  Fl::screen_work_area(sx, sy, sw, sh, mx, my);
  x = sx + (sw - win->w()) / 2;
  y = sy + (sh - win->h()) / 2;
  win->position(x < sx ? sx : x, y < sy ? sy : y);
#if FL_API_VERSION >= 10400
  win->screen_num(Fl::screen_num(mx, my));
#endif
}

static inline void fltk_center_modal(void*)
{
  Fl_Window* win = Fl::modal();
  if (win)
    fltk_center(win);
}

// The same for the next fl_message(), fl_alert() or fl_choice(). Their
// window can't be reached before it is shown, so this moves it as soon as
// it is up (they are modal).
static inline void fltk_center_message()
{
  Fl::add_timeout(0.0, fltk_center_modal);
}

#endif
