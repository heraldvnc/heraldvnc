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

// -=- UiHelpers.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <winvnc/UiHelpers.h>

using namespace winvnc;
using namespace winvnc::ui;

std::wstring winvnc::ui::widen(const std::string& s)
{
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), s.size(), &w[0], n);
  return w;
}

UINT winvnc::ui::windowDpi(HWND hwnd)
{
  typedef UINT (WINAPI *Fn)(HWND);
  static Fn fn = (Fn)(void*)GetProcAddress(GetModuleHandleA("user32.dll"),
                                           "GetDpiForWindow");
  if (fn && hwnd) {
    UINT dpi = fn(hwnd);
    if (dpi)
      return dpi;
  }
  HDC dc = GetDC(nullptr);
  UINT dpi = GetDeviceCaps(dc, LOGPIXELSX);
  ReleaseDC(nullptr, dc);
  return dpi;
}

UINT winvnc::ui::monitorDpi(HMONITOR monitor)
{
  typedef HRESULT (WINAPI *Fn)(HMONITOR, int, UINT*, UINT*);
  static HMODULE shcore = LoadLibraryExA("shcore.dll", nullptr,
                                         LOAD_LIBRARY_SEARCH_SYSTEM32);
  static Fn fn = shcore ? (Fn)(void*)GetProcAddress(shcore,
                                                    "GetDpiForMonitor")
                        : nullptr;
  UINT x, y;
  // MDT_EFFECTIVE_DPI
  if (fn && SUCCEEDED(fn(monitor, 0, &x, &y)))
    return x;
  return windowDpi(nullptr);
}

int winvnc::ui::scale(int v, UINT dpi)
{
  return MulDiv(v, dpi, 96);
}

HFONT winvnc::ui::makeFont(UINT dpi, int points, bool bold)
{
  return CreateFontW(-MulDiv(points, dpi, 72), 0, 0, 0,
                     bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                     CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}

// Lays the runs out word by word, wrapping at width if asked; without
// wrapping, cuts the end off with an ellipsis. Returns the lines used.
int winvnc::ui::layout(HDC dc, const std::vector<TextRun>& runs, int width,
                  bool wrap, int lineHeight, std::vector<Piece>* pieces,
                  int* usedWidth)
{
  int x = 0, y = 0, lines = 1;
  SIZE sz;

  pieces->clear();
  *usedWidth = 0;
  for (const TextRun& r : runs) {
    std::wstring text = widen(r.text);
    size_t pos = 0;
    while (pos < text.size()) {
      // A word and the spaces after it
      size_t end = text.find(L' ', pos);
      end = (end == std::wstring::npos) ? text.size() :
            text.find_first_not_of(L' ', end);
      if (end == std::wstring::npos)
        end = text.size();
      std::wstring word = text.substr(pos, end - pos);
      pos = end;

      GetTextExtentPoint32W(dc, word.c_str(), word.size(), &sz);
      if (wrap && (x > 0) && (x + sz.cx > width)) {
        x = 0;
        y += lineHeight;
        lines++;
      }
      pieces->push_back({word, r.alert, x, y});
      x += sz.cx;
      if (x > *usedWidth)
        *usedWidth = x;
    }
  }

  if (!wrap && (*usedWidth > width)) {
    const wchar_t* ellipsis = L"\x2026";
    SIZE e;
    GetTextExtentPoint32W(dc, ellipsis, 1, &e);
    while (!pieces->empty()) {
      Piece& p = pieces->back();
      GetTextExtentPoint32W(dc, p.text.c_str(), p.text.size(), &sz);
      if (p.x + sz.cx + e.cx <= width)
        break;
      pieces->pop_back();
    }
    int ex = 0;
    if (!pieces->empty()) {
      Piece& p = pieces->back();
      GetTextExtentPoint32W(dc, p.text.c_str(), p.text.size(), &sz);
      ex = p.x + sz.cx;
    }
    pieces->push_back({ellipsis, false, ex, 0});
    *usedWidth = ex + e.cx;
  }

  return lines;
}

void winvnc::ui::drawPieces(HDC dc, const std::vector<Piece>& pieces, int left,
                       int top, COLORREF normal, COLORREF alert)
{
  SetBkMode(dc, TRANSPARENT);
  for (const Piece& p : pieces) {
    SetTextColor(dc, p.alert ? alert : normal);
    TextOutW(dc, left + p.x, top + p.y, p.text.c_str(), p.text.size());
  }
}

void winvnc::ui::drawDot(HDC dc, int cx, int cy, int r)
{
  HBRUSH brush = CreateSolidBrush(Red);
  HGDIOBJ oldBrush = SelectObject(dc, brush);
  HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
  Ellipse(dc, cx - r, cy - r, cx + r + 1, cy + r + 1);
  SelectObject(dc, oldPen);
  SelectObject(dc, oldBrush);
  DeleteObject(brush);
}

