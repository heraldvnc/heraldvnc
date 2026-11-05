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

// -=- Notifier.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <core/LogWriter.h>

#include <winvnc/Notifier.h>

#include <shellapi.h>

using namespace core;
using namespace winvnc;

static LogWriter vlog("Notifier");

static const UINT WM_NOTIFIER_UPDATE = WM_APP + 1;
static const UINT WM_NOTIFIER_REBUILD = WM_APP + 2;
static const UINT WM_BANNER_APPBAR = WM_APP + 3;
static const UINT_PTR TIMER_TOAST = 1;
static const int ID_DISCONNECT = 100;
static const int ID_MENU_ALL = 999;
static const int ID_MENU_FIRST = 1000;

// The colours of the HeraldVNC identity (D27); red means "connected"
static const COLORREF Navy = RGB(0x14, 0x21, 0x3d);
static const COLORREF Red = RGB(0xd6, 0x28, 0x39);
static const COLORREF RedOnNavy = RGB(0xff, 0x6b, 0x78);
static const COLORREF Ink = RGB(0x1b, 0x1b, 0x1b);
static const COLORREF Border = RGB(0xc8, 0xc8, 0xc8);

// Sizes in DIPs
static const int ToastWidth = 360;
static const int ToastPadding = 14;
static const int ToastMargin = 16;
static const int ButtonWidth = 110;
static const int ButtonHeight = 28;
static const int BannerHeight = 28;

struct Banner {
  HWND hwnd;
  RECT monitor;
};

struct Notifier::Impl {
  Handler* handler;

  // Shared with other threads, under lock
  std::mutex lock;
  std::condition_variable ready;
  bool started = false;
  std::vector<Session> pending;
  Settings pendingSettings;
  HWND control = nullptr;

  // The notifier's thread only
  std::vector<Session> sessions;
  std::vector<TextRun> runs;
  Settings settings;
  HWND toast = nullptr;
  HWND toastButton = nullptr;
  std::vector<Banner> banners;
};


//
// -=- Helpers
//

static std::wstring widen(const std::string& s)
{
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), s.size(), nullptr, 0);
  std::wstring w(n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), s.size(), &w[0], n);
  return w;
}

static UINT windowDpi(HWND hwnd)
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

static UINT monitorDpi(HMONITOR monitor)
{
  typedef HRESULT (WINAPI *Fn)(HMONITOR, int, UINT*, UINT*);
  static HMODULE shcore = LoadLibraryA("shcore.dll");
  static Fn fn = shcore ? (Fn)(void*)GetProcAddress(shcore,
                                                    "GetDpiForMonitor")
                        : nullptr;
  UINT x, y;
  // MDT_EFFECTIVE_DPI
  if (fn && SUCCEEDED(fn(monitor, 0, &x, &y)))
    return x;
  return windowDpi(nullptr);
}

static int scale(int v, UINT dpi)
{
  return MulDiv(v, dpi, 96);
}

static HFONT makeFont(UINT dpi, int points, bool bold)
{
  return CreateFontW(-MulDiv(points, dpi, 72), 0, 0, 0,
                     bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
                     DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                     CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}

struct Piece {
  std::wstring text;
  bool alert;
  int x, y;
};

// Lays the runs out word by word, wrapping at width if asked; without
// wrapping, cuts the end off with an ellipsis. Returns the lines used.
static int layout(HDC dc, const std::vector<TextRun>& runs, int width,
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

static void drawPieces(HDC dc, const std::vector<Piece>& pieces, int left,
                       int top, COLORREF normal, COLORREF alert)
{
  SetBkMode(dc, TRANSPARENT);
  for (const Piece& p : pieces) {
    SetTextColor(dc, p.alert ? alert : normal);
    TextOutW(dc, left + p.x, top + p.y, p.text.c_str(), p.text.size());
  }
}

static void drawDot(HDC dc, int cx, int cy, int r)
{
  HBRUSH brush = CreateSolidBrush(Red);
  HGDIOBJ oldBrush = SelectObject(dc, brush);
  HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
  Ellipse(dc, cx - r, cy - r, cx + r + 1, cy + r + 1);
  SelectObject(dc, oldPen);
  SelectObject(dc, oldBrush);
  DeleteObject(brush);
}

// Disconnect, from the toast's button or a click on the banner. With
// one session and confirm false, at once; otherwise through a menu.
static void disconnectFrom(Notifier::Impl* im, HWND hwnd, POINT pt,
                           bool confirm)
{
  if (im->sessions.empty())
    return;

  if ((im->sessions.size() == 1) && !confirm) {
    im->handler->disconnectSession(im->sessions[0].id);
    return;
  }

  HMENU menu = CreatePopupMenu();
  for (size_t i = 0; i < im->sessions.size(); i++) {
    const Session& s = im->sessions[i];
    std::wstring item = L"Disconnect " + widen(displayName(s)) + L" at " +
                        widen(s.address);
    AppendMenuW(menu, MF_STRING, ID_MENU_FIRST + i, item.c_str());
  }
  if (im->sessions.size() > 1) {
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ID_MENU_ALL, L"Disconnect all");
  }

  SetForegroundWindow(hwnd);
  int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY |
                           TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
  PostMessage(hwnd, WM_NULL, 0, 0);
  DestroyMenu(menu);

  if (cmd == ID_MENU_ALL)
    im->handler->disconnectAllSessions();
  else if ((cmd >= ID_MENU_FIRST) &&
           ((size_t)(cmd - ID_MENU_FIRST) < im->sessions.size()))
    im->handler->disconnectSession(im->sessions[cmd - ID_MENU_FIRST].id);
}


//
// -=- The toast
//

// The toast's layout for the current text, at the primary monitor's DPI
struct ToastLayout {
  UINT dpi;
  int width, height, pad, titleHeight, lineHeight, textTop;
  RECT close;
};

static ToastLayout toastLayout(Notifier::Impl* im, HDC dc,
                               std::vector<Piece>* pieces)
{
  ToastLayout l;
  POINT origin = {0, 0};
  int used, lines;

  l.dpi = monitorDpi(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY));
  l.width = scale(ToastWidth, l.dpi);
  l.pad = scale(ToastPadding, l.dpi);
  l.titleHeight = scale(20, l.dpi);
  l.lineHeight = scale(19, l.dpi);
  l.textTop = l.pad + l.titleHeight + scale(6, l.dpi);

  HFONT font = makeFont(l.dpi, 10, false);
  HGDIOBJ old = SelectObject(dc, font);
  lines = layout(dc, im->runs, l.width - 2 * l.pad, true, l.lineHeight,
                 pieces, &used);
  SelectObject(dc, old);
  DeleteObject(font);

  l.height = l.textTop + lines * l.lineHeight + scale(10, l.dpi) +
             scale(ButtonHeight, l.dpi) + l.pad;
  int c = scale(24, l.dpi);
  l.close = {l.width - c - scale(4, l.dpi), scale(4, l.dpi),
             l.width - scale(4, l.dpi), scale(4, l.dpi) + c};
  return l;
}

static void placeToast(Notifier::Impl* im)
{
  std::vector<Piece> pieces;
  RECT work;
  HDC dc = GetDC(im->toast);
  ToastLayout l = toastLayout(im, dc, &pieces);
  ReleaseDC(im->toast, dc);

  // Bottom right of the primary monitor, above the taskbar
  SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
  int margin = scale(ToastMargin, l.dpi);
  SetWindowPos(im->toast, HWND_TOPMOST, work.right - l.width - margin,
               work.bottom - l.height - margin, l.width, l.height,
               SWP_NOACTIVATE | SWP_SHOWWINDOW);

  int bw = scale(ButtonWidth, l.dpi), bh = scale(ButtonHeight, l.dpi);
  SetWindowPos(im->toastButton, nullptr, l.width - l.pad - bw,
               l.height - l.pad - bh, bw, bh, SWP_NOZORDER | SWP_NOACTIVATE);
  SetWindowTextW(im->toastButton, im->sessions.size() > 1 ?
                 L"Disconnect\x2026" : L"Disconnect");
  HFONT font = makeFont(l.dpi, 9, false);
  HFONT oldFont = (HFONT)SendMessage(im->toastButton, WM_GETFONT, 0, 0);
  SendMessage(im->toastButton, WM_SETFONT, (WPARAM)font, TRUE);
  if (oldFont)
    DeleteObject(oldFont);

  InvalidateRect(im->toast, nullptr, TRUE);
}

static void hideToast(Notifier::Impl* im)
{
  if (!im->toast)
    return;
  KillTimer(im->toast, TIMER_TOAST);
  ShowWindow(im->toast, SW_HIDE);
}

static LRESULT CALLBACK toastProc(HWND hwnd, UINT msg, WPARAM wParam,
                                  LPARAM lParam)
{
  Notifier::Impl* im = (Notifier::Impl*)GetWindowLongPtr(hwnd, GWLP_USERDATA);

  switch (msg) {
  case WM_NCCREATE:
    SetWindowLongPtr(hwnd, GWLP_USERDATA,
                     (LONG_PTR)((CREATESTRUCT*)lParam)->lpCreateParams);
    break;

  case WM_PAINT:
    {
      PAINTSTRUCT ps;
      std::vector<Piece> pieces;
      HDC dc = BeginPaint(hwnd, &ps);
      ToastLayout l = toastLayout(im, dc, &pieces);
      RECT rc = {0, 0, l.width, l.height};

      FillRect(dc, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));
      HBRUSH border = CreateSolidBrush(Border);
      FrameRect(dc, &rc, border);
      DeleteObject(border);

      // Title: a red dot and the name
      drawDot(dc, l.pad + scale(5, l.dpi), l.pad + l.titleHeight / 2,
              scale(5, l.dpi));
      HFONT bold = makeFont(l.dpi, 10, true);
      HGDIOBJ old = SelectObject(dc, bold);
      SetBkMode(dc, TRANSPARENT);
      SetTextColor(dc, Ink);
      RECT title = {l.pad + scale(16, l.dpi), l.pad, l.width - l.pad,
                    l.pad + l.titleHeight};
      DrawTextW(dc, L"HeraldVNC", -1, &title,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, old);
      DeleteObject(bold);

      // Close
      HFONT symbol = makeFont(l.dpi, 11, false);
      old = SelectObject(dc, symbol);
      SetTextColor(dc, RGB(0x60, 0x60, 0x60));
      DrawTextW(dc, L"\x2715", -1, &l.close,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      SelectObject(dc, old);
      DeleteObject(symbol);

      HFONT font = makeFont(l.dpi, 10, false);
      old = SelectObject(dc, font);
      drawPieces(dc, pieces, l.pad, l.textTop, Ink, Red);
      SelectObject(dc, old);
      DeleteObject(font);

      EndPaint(hwnd, &ps);
      return 0;
    }

  case WM_LBUTTONUP:
    {
      std::vector<Piece> pieces;
      HDC dc = GetDC(hwnd);
      ToastLayout l = toastLayout(im, dc, &pieces);
      ReleaseDC(hwnd, dc);
      POINT pt = {(short)LOWORD(lParam), (short)HIWORD(lParam)};
      if (PtInRect(&l.close, pt))
        hideToast(im);
      return 0;
    }

  case WM_COMMAND:
    if (LOWORD(wParam) == ID_DISCONNECT) {
      RECT rc;
      GetWindowRect(im->toastButton, &rc);
      disconnectFrom(im, hwnd, {rc.left, rc.bottom}, false);
      return 0;
    }
    break;

  case WM_TIMER:
    if (wParam == TIMER_TOAST) {
      // Not while the user is looking at it with the mouse
      RECT rc;
      POINT pt;
      GetWindowRect(hwnd, &rc);
      GetCursorPos(&pt);
      if (PtInRect(&rc, pt)) {
        SetTimer(hwnd, TIMER_TOAST, 1000, nullptr);
        return 0;
      }
      hideToast(im);
      return 0;
    }
    break;

  case WM_MOUSEACTIVATE:
    return MA_NOACTIVATE;

  case WM_DPICHANGED:
  case WM_DISPLAYCHANGE:
    if (IsWindowVisible(hwnd))
      placeToast(im);
    break;
  }

  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void showToast(Notifier::Impl* im, bool restartTimer)
{
  if (!im->toast) {
    im->toast = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                                WS_EX_NOACTIVATE,
                                L"HeraldVNCToast", L"HeraldVNC", WS_POPUP,
                                0, 0, 10, 10, nullptr, nullptr,
                                GetModuleHandle(nullptr), im);
    im->toastButton = CreateWindowW(L"BUTTON", L"Disconnect",
                                    WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                    0, 0, 10, 10, im->toast,
                                    (HMENU)(INT_PTR)ID_DISCONNECT,
                                    GetModuleHandle(nullptr), nullptr);
    if (!im->toast || !im->toastButton) {
      vlog.error("Unable to create the toast: %lu", GetLastError());
      return;
    }
  }

  placeToast(im);
  if (restartTimer) {
    int seconds = im->settings.toastSeconds;
    if (seconds < 3)
      seconds = 3;
    if (seconds > 10)
      seconds = 10;
    SetTimer(im->toast, TIMER_TOAST, seconds * 1000, nullptr);
  }
}


//
// -=- The banners
//

static Banner* findBanner(Notifier::Impl* im, HWND hwnd)
{
  for (Banner& b : im->banners) {
    if (b.hwnd == hwnd)
      return &b;
  }
  return nullptr;
}

static void placeBanner(const Banner& b)
{
  APPBARDATA abd = {};
  UINT dpi = monitorDpi(MonitorFromRect(&b.monitor,
                                        MONITOR_DEFAULTTONEAREST));
  int h = scale(BannerHeight, dpi);

  // Reserve the space like a taskbar, so no window goes under it
  abd.cbSize = sizeof(abd);
  abd.hWnd = b.hwnd;
  abd.uEdge = ABE_TOP;
  abd.rc = {b.monitor.left, b.monitor.top, b.monitor.right,
            b.monitor.top + h};
  SHAppBarMessage(ABM_QUERYPOS, &abd);
  abd.rc.bottom = abd.rc.top + h;
  SHAppBarMessage(ABM_SETPOS, &abd);
  SetWindowPos(b.hwnd, HWND_TOPMOST, abd.rc.left, abd.rc.top,
               abd.rc.right - abd.rc.left, abd.rc.bottom - abd.rc.top,
               SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(b.hwnd, nullptr, TRUE);
}

static LRESULT CALLBACK bannerProc(HWND hwnd, UINT msg, WPARAM wParam,
                                   LPARAM lParam)
{
  Notifier::Impl* im = (Notifier::Impl*)GetWindowLongPtr(hwnd, GWLP_USERDATA);

  switch (msg) {
  case WM_NCCREATE:
    SetWindowLongPtr(hwnd, GWLP_USERDATA,
                     (LONG_PTR)((CREATESTRUCT*)lParam)->lpCreateParams);
    break;

  case WM_BANNER_APPBAR:
    if (wParam == ABN_POSCHANGED) {
      Banner* b = findBanner(im, hwnd);
      if (b)
        placeBanner(*b);
    }
    return 0;

  case WM_PAINT:
    {
      PAINTSTRUCT ps;
      RECT rc;
      std::vector<Piece> pieces;
      int used;
      HDC dc = BeginPaint(hwnd, &ps);
      UINT dpi = windowDpi(hwnd);

      GetClientRect(hwnd, &rc);
      HBRUSH bg = CreateSolidBrush(Navy);
      FillRect(dc, &rc, bg);
      DeleteObject(bg);

      int dotR = scale(5, dpi), gap = scale(10, dpi);
      int avail = rc.right - 2 * (scale(16, dpi) + 2 * dotR + gap);
      HFONT font = makeFont(dpi, 10, true);
      HGDIOBJ old = SelectObject(dc, font);
      layout(dc, im->runs, avail, false, 0, &pieces, &used);
      TEXTMETRICW tm;
      GetTextMetricsW(dc, &tm);
      int left = (rc.right - used) / 2;
      int top = (rc.bottom - tm.tmHeight) / 2;
      drawPieces(dc, pieces, left, top, RGB(0xff, 0xff, 0xff), RedOnNavy);
      SelectObject(dc, old);
      DeleteObject(font);

      // A red dot either side of the text
      drawDot(dc, left - gap - dotR, rc.bottom / 2, dotR);
      drawDot(dc, left + used + gap + dotR, rc.bottom / 2, dotR);

      EndPaint(hwnd, &ps);
      return 0;
    }

  case WM_LBUTTONUP:
  case WM_RBUTTONUP:
    {
      POINT pt;
      GetCursorPos(&pt);
      disconnectFrom(im, hwnd, pt, true);
      return 0;
    }

  case WM_MOUSEACTIVATE:
    return MA_NOACTIVATE;

  // Not WM_SETTINGCHANGE: placing an AppBar changes the work area, which
  // sends one, so that would never end
  case WM_DISPLAYCHANGE:
  case WM_DPICHANGED:
    // Monitors came or went, or moved: start over
    PostMessage(im->control, WM_NOTIFIER_REBUILD, 0, 0);
    break;
  }

  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static BOOL CALLBACK addMonitor(HMONITOR monitor, HDC, LPRECT, LPARAM data)
{
  std::vector<RECT>* rects = (std::vector<RECT>*)data;
  MONITORINFO mi = {};
  mi.cbSize = sizeof(mi);
  if (GetMonitorInfo(monitor, &mi))
    rects->push_back(mi.rcMonitor);
  return TRUE;
}

static void hideBanners(Notifier::Impl* im)
{
  for (Banner& b : im->banners) {
    APPBARDATA abd = {};
    abd.cbSize = sizeof(abd);
    abd.hWnd = b.hwnd;
    SHAppBarMessage(ABM_REMOVE, &abd);
    DestroyWindow(b.hwnd);
  }
  im->banners.clear();
}

static void showBanners(Notifier::Impl* im)
{
  if (im->banners.empty()) {
    std::vector<RECT> monitors;
    EnumDisplayMonitors(nullptr, nullptr, addMonitor, (LPARAM)&monitors);
    for (const RECT& m : monitors) {
      Banner b;
      b.monitor = m;
      b.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW |
                               WS_EX_NOACTIVATE,
                               L"HeraldVNCBanner", L"HeraldVNC", WS_POPUP,
                               m.left, m.top, m.right - m.left, 1, nullptr,
                               nullptr, GetModuleHandle(nullptr), im);
      if (!b.hwnd) {
        vlog.error("Unable to create a banner: %lu", GetLastError());
        continue;
      }
      APPBARDATA abd = {};
      abd.cbSize = sizeof(abd);
      abd.hWnd = b.hwnd;
      abd.uCallbackMessage = WM_BANNER_APPBAR;
      SHAppBarMessage(ABM_NEW, &abd);
      im->banners.push_back(b);
    }
  }

  for (const Banner& b : im->banners)
    placeBanner(b);
}


//
// -=- Notifier
//

static void apply(Notifier::Impl* im, const std::vector<Session>& sessions,
                  const Notifier::Settings& settings)
{
  bool someoneNew = hasNewSession(im->sessions, sessions);

  im->sessions = sessions;
  im->settings = settings;
  im->runs = notificationText(sessions);

  if (sessions.empty() || settings.indicatorOff) {
    hideToast(im);
    hideBanners(im);
    return;
  }

  if (settings.banner)
    showBanners(im);
  else
    hideBanners(im);

  // A toast for someone new; otherwise keep one that's up current
  if (someoneNew)
    showToast(im, true);
  else if (im->toast && IsWindowVisible(im->toast))
    showToast(im, false);
}

static LRESULT CALLBACK controlProc(HWND hwnd, UINT msg, WPARAM wParam,
                                    LPARAM lParam)
{
  Notifier::Impl* im = (Notifier::Impl*)GetWindowLongPtr(hwnd, GWLP_USERDATA);

  switch (msg) {
  case WM_NCCREATE:
    SetWindowLongPtr(hwnd, GWLP_USERDATA,
                     (LONG_PTR)((CREATESTRUCT*)lParam)->lpCreateParams);
    break;

  case WM_NOTIFIER_UPDATE:
  case WM_NOTIFIER_REBUILD:
    {
      std::vector<Session> sessions;
      Notifier::Settings settings;
      {
        const std::lock_guard<std::mutex> a(im->lock);
        sessions = im->pending;
        settings = im->pendingSettings;
      }
      if (msg == WM_NOTIFIER_REBUILD)
        hideBanners(im);
      apply(im, sessions, settings);
      return 0;
    }

  case WM_CLOSE:
    hideToast(im);
    hideBanners(im);
    if (im->toast)
      DestroyWindow(im->toast);
    DestroyWindow(hwnd);
    PostQuitMessage(0);
    return 0;
  }

  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static void registerClass(const wchar_t* name, WNDPROC proc, HBRUSH bg)
{
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = proc;
  wc.hInstance = GetModuleHandle(nullptr);
  wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
  wc.hbrBackground = bg;
  wc.lpszClassName = name;
  RegisterClassExW(&wc);
}

Notifier::Notifier(Handler* handler)
  : impl(new Impl)
{
  impl->handler = handler;
  thread = std::thread(&Notifier::threadMain, this);
  std::unique_lock<std::mutex> l(impl->lock);
  impl->ready.wait(l, [this]() { return impl->started; });
}

Notifier::~Notifier()
{
  {
    const std::lock_guard<std::mutex> a(impl->lock);
    if (impl->control)
      PostMessage(impl->control, WM_CLOSE, 0, 0);
  }
  thread.join();
  delete impl;
}

void Notifier::update(const std::vector<Session>& sessions)
{
  const std::lock_guard<std::mutex> a(impl->lock);
  impl->pending = sessions;
  if (impl->control)
    PostMessage(impl->control, WM_NOTIFIER_UPDATE, 0, 0);
}

void Notifier::setSettings(const Settings& settings)
{
  const std::lock_guard<std::mutex> a(impl->lock);
  impl->pendingSettings = settings;
  if (impl->control)
    PostMessage(impl->control, WM_NOTIFIER_UPDATE, 0, 0);
}

void Notifier::threadMain()
{
  Impl* im = impl;

  registerClass(L"HeraldVNCNotifier", controlProc, nullptr);
  registerClass(L"HeraldVNCToast", toastProc,
                (HBRUSH)GetStockObject(WHITE_BRUSH));
  registerClass(L"HeraldVNCBanner", bannerProc, nullptr);

  HWND hwnd = CreateWindowExW(0, L"HeraldVNCNotifier", L"", 0, 0, 0, 0, 0,
                              HWND_MESSAGE, nullptr, GetModuleHandle(nullptr),
                              im);
  {
    const std::lock_guard<std::mutex> a(im->lock);
    im->control = hwnd;
    im->started = true;
  }
  im->ready.notify_all();
  if (!hwnd) {
    vlog.error("Unable to create the notifier window: %lu", GetLastError());
    return;
  }

  MSG msg;
  while (GetMessage(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessage(&msg);
  }

  const std::lock_guard<std::mutex> a(im->lock);
  im->control = nullptr;
}
