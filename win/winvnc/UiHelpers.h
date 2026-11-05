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

// -=- UiHelpers.h
//
// Drawing helpers shared by the notifications and the approval prompt:
// per-monitor DPI, fonts, the HeraldVNC colours (D27) and text with
// some pieces in red.

#ifndef __WINVNC_UI_HELPERS_H__
#define __WINVNC_UI_HELPERS_H__

#include <winsock2.h>
#include <windows.h>

#include <string>
#include <vector>

#include <winvnc/Notification.h>

namespace winvnc {
  namespace ui {

    // Red means "connected"
    const COLORREF Navy = RGB(0x14, 0x21, 0x3d);
    const COLORREF Red = RGB(0xd6, 0x28, 0x39);
    const COLORREF RedOnNavy = RGB(0xff, 0x6b, 0x78);
    const COLORREF Ink = RGB(0x1b, 0x1b, 0x1b);
    const COLORREF Border = RGB(0xc8, 0xc8, 0xc8);

    std::wstring widen(const std::string& s);

    UINT windowDpi(HWND hwnd);
    UINT monitorDpi(HMONITOR monitor);
    // From DIPs
    int scale(int v, UINT dpi);
    HFONT makeFont(UINT dpi, int points, bool bold);

    struct Piece {
      std::wstring text;
      bool alert;
      int x, y;
    };

    // Lays the runs out word by word, wrapping at width if asked;
    // without wrapping, cuts the end off with an ellipsis. Returns the
    // number of lines.
    int layout(HDC dc, const std::vector<TextRun>& runs, int width,
               bool wrap, int lineHeight, std::vector<Piece>* pieces,
               int* usedWidth);
    void drawPieces(HDC dc, const std::vector<Piece>& pieces, int left,
                    int top, COLORREF normal, COLORREF alert);
    void drawDot(HDC dc, int cx, int cy, int r);

  };
};

#endif
