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

// -=- Notifier.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <core/LogWriter.h>

#include <winvnc/Notifier.h>
#include <winvnc/UiHelpers.h>

#include <shellapi.h>
#include <dwmapi.h>
#include <wchar.h>

using namespace core;
using namespace winvnc;
using namespace winvnc::ui;

static LogWriter vlog("Notifier");

// Whether a window's thread answers within a couple of seconds: a hung
// UI shows nothing (D47). A window that isn't there yet doesn't count.
static bool windowAnswers(HWND hwnd)
{
  DWORD_PTR result;
  if (!hwnd)
    return true;
  return SendMessageTimeoutW(hwnd, WM_NULL, 0, 0,
                             SMTO_ABORTIFHUNG | SMTO_BLOCK, 2000,
                             &result) != 0;
}

static const UINT WM_NOTIFIER_UPDATE = WM_APP + 1;
static const UINT WM_NOTIFIER_REBUILD = WM_APP + 2;
static const UINT WM_BANNER_APPBAR = WM_APP + 3;
static const UINT_PTR TIMER_TOAST = 1;
// Keeps the banners on top, and notices when something covers them
static const UINT_PTR TIMER_BANNER = 2;
static const UINT BannerWatchInterval = 500;
// Covered this long counts (menus, tooltips and the Start menu come and
// go quicker)
static const uint64_t BannerCoveredAfter = 3000;
static const int ID_DISCONNECT = 100;
static const int ID_MENU_ALL = 999;
static const int ID_MENU_FIRST = 1000;


// Sizes in DIPs
static const int ToastWidth = 360;
static const int ToastPadding = 14;
static const int ToastMargin = 16;
static const int ButtonWidth = 110;
static const int ButtonHeight = 28;

// The banner at each size: height, font, dots and spacing
struct BannerStyle {
  int height;
  int points;
  int dot;
  int gap;
  int margin;
};
static const BannerStyle BannerStyles[] = {
  {14, 6, 2, 6,  8},  // Small
  {16, 7, 3, 7, 10},  // Medium
  {18, 8, 3, 8, 12},  // Large
};

static const BannerStyle& bannerStyle(Notifier::BannerSize size)
{
  return BannerStyles[(int)size];
}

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
  // Something other than us over a banner: since when, and whose
  uint64_t coveredSince = 0;
  bool coveredReported = false;
};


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

static void placeBanner(Notifier::Impl* im, const Banner& b)
{
  APPBARDATA abd = {};
  UINT dpi = monitorDpi(MonitorFromRect(&b.monitor,
                                        MONITOR_DEFAULTTONEAREST));
  int h = scale(bannerStyle(im->settings.bannerSize).height, dpi);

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
        placeBanner(im, *b);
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

      const BannerStyle& style = bannerStyle(im->settings.bannerSize);
      int dotR = scale(style.dot, dpi), gap = scale(style.gap, dpi);
      int avail = rc.right - 2 * (scale(style.margin, dpi) + 2 * dotR + gap);
      HFONT font = makeFont(dpi, style.points, true);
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
  KillTimer(im->control, TIMER_BANNER);
  im->coveredSince = 0;
  if (im->coveredReported) {
    im->coveredReported = false;
    im->handler->bannerCovered("", false);
  }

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
    placeBanner(im, b);
  SetTimer(im->control, TIMER_BANNER, BannerWatchInterval, nullptr);
}

// The program a window belongs to, by file name ("" if unknown)
static std::string programOf(HWND hwnd)
{
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!proc)
    return "";
  wchar_t path[MAX_PATH];
  DWORD len = MAX_PATH;
  bool ok = QueryFullProcessImageNameW(proc, 0, path, &len);
  CloseHandle(proc);
  if (!ok)
    return "";
  const wchar_t* name = wcsrchr(path, L'\\');
  name = name ? name + 1 : path;
  char out[MAX_PATH * 3];
  int n = WideCharToMultiByte(CP_UTF8, 0, name, -1, out, sizeof(out),
                              nullptr, nullptr);
  return n > 0 ? std::string(out) : std::string();
}

// A visible window of someone else's above the banner in the z-order,
// overlapping it, or nullptr
static HWND coveringWindow(HWND banner)
{
  RECT br, wr, overlap;
  DWORD self = GetCurrentProcessId();

  if (!GetWindowRect(banner, &br))
    return nullptr;
  for (HWND w = GetWindow(banner, GW_HWNDPREV); w;
       w = GetWindow(w, GW_HWNDPREV)) {
    DWORD pid = 0;
    BOOL cloaked = FALSE;
    if (!IsWindowVisible(w))
      continue;
    GetWindowThreadProcessId(w, &pid);
    if (pid == self)
      continue;
    // Windows on another virtual desktop, or not drawn at all
    if ((DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked,
                               sizeof(cloaked)) == S_OK) && cloaked)
      continue;
    if (GetWindowRect(w, &wr) && IntersectRect(&overlap, &br, &wr))
      return w;
  }
  return nullptr;
}

// Every half second while the banners show: back on top of a window
// that covers them, and notice one that stays over them anyway. Only
// when covered: each raise counts as a change on screen, which the
// server would capture and send.
static void watchBanners(Notifier::Impl* im)
{
  HWND cover = nullptr;
  uint64_t now = GetTickCount64();

  // Look first: right after we go on top, nothing would be above us
  for (const Banner& b : im->banners) {
    HWND over = coveringWindow(b.hwnd);
    if (!over)
      continue;
    if (!cover)
      cover = over;
    SetWindowPos(b.hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                 SWP_NOOWNERZORDER);
  }

  if (!cover) {
    im->coveredSince = 0;
    if (im->coveredReported) {
      im->coveredReported = false;
      vlog.info("The banner can be seen again");
      im->handler->bannerCovered("", false);
    }
    return;
  }

  if (!im->coveredSince)
    im->coveredSince = now;
  if (!im->coveredReported && (now - im->coveredSince >= BannerCoveredAfter)) {
    std::string by = programOf(cover);
    im->coveredReported = true;
    vlog.error("The banner is covered by a window of %s",
               by.empty() ? "an unknown program" : by.c_str());
    im->handler->bannerCovered(by, true);
  }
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
  if (settings.toastSeconds <= 0)
    hideToast(im);
  else if (someoneNew)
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

  case WM_TIMER:
    if (wParam == TIMER_BANNER)
      watchBanners(im);
    return 0;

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

bool Notifier::responsive()
{
  HWND hwnd;
  {
    const std::lock_guard<std::mutex> a(impl->lock);
    hwnd = impl->control;
  }
  return windowAnswers(hwnd);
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
