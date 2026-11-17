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
// Keeps the banners on top, and notices when something covers them
static const UINT_PTR TIMER_BANNER = 2;
static const UINT BannerWatchInterval = 500;
// Covered this long counts (menus, tooltips and the Start menu come and
// go quicker)
static const uint64_t BannerCoveredAfter = 3000;
static const int ID_MENU_ALL = 999;
static const int ID_MENU_FIRST = 1000;


// Sizes in DIPs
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
  bool appbar;   // registered as a taskbar-like bar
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
  std::vector<Banner> banners;
  // Something other than us over a banner: since when, and whose
  uint64_t coveredSince = 0;
  bool coveredReported = false;
};


// Disconnect, from a click on the banner. With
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
  UINT dpi = monitorDpi(MonitorFromRect(&b.monitor,
                                        MONITOR_DEFAULTTONEAREST));
  int h = scale(bannerStyle(im->settings.bannerSize).height, dpi);

  if (!b.appbar) {
    // Floating: on top of everything, taking no space from any window
    SetWindowPos(b.hwnd, HWND_TOPMOST, b.monitor.left, b.monitor.top,
                 b.monitor.right - b.monitor.left, h,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(b.hwnd, nullptr, TRUE);
    return;
  }

  // Reserve the space like a taskbar, so no window goes under it
  APPBARDATA abd = {};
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
      // As many names as fit across the screen, then "and N more"
      static const size_t caps[] = {0, 4, 3, 2, 1};
      for (size_t c = 0; c < sizeof(caps) / sizeof(caps[0]); c++) {
        std::vector<TextRun> runs = notificationText(im->sessions, caps[c]);
        TEXTMETRICW m;
        GetTextMetricsW(dc, &m);
        bool last = c + 1 == sizeof(caps) / sizeof(caps[0]);
        pieces.clear();
        if ((layout(dc, runs, avail, true, m.tmHeight, &pieces, &used) <= 1) ||
            last) {
          if (last && used > avail)
            layout(dc, runs, avail, false, 0, &pieces, &used);
          break;
        }
      }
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
    if (b.appbar) {
      APPBARDATA abd = {};
      abd.cbSize = sizeof(abd);
      abd.hWnd = b.hwnd;
      SHAppBarMessage(ABM_REMOVE, &abd);
    }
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
      b.appbar = im->settings.bannerReserve;
      if (b.appbar) {
        APPBARDATA abd = {};
        abd.cbSize = sizeof(abd);
        abd.hWnd = b.hwnd;
        abd.uCallbackMessage = WM_BANNER_APPBAR;
        SHAppBarMessage(ABM_NEW, &abd);
      }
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
  // The other kind of banner: start over
  if (settings.bannerReserve != im->settings.bannerReserve)
    hideBanners(im);

  im->sessions = sessions;
  im->settings = settings;
  // The toast names a few and counts the rest; the banner fits to its width
  im->runs = notificationText(sessions, 4);

  if (sessions.empty() || settings.indicatorOff) {
    hideBanners(im);
    return;
  }

  if (settings.banner)
    showBanners(im);
  else
    hideBanners(im);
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
    hideBanners(im);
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
