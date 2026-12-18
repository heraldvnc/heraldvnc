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

// -=- PromptWindow.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <winvnc/PromptWindow.h>
#include <winvnc/UiHelpers.h>

#include <commctrl.h>

#include <condition_variable>

#include <core/LogWriter.h>

#include <rfb_win32/Service.h>

using namespace core;
using namespace winvnc;
using namespace herald;
using namespace herald::access;
using namespace winvnc::ui;

static LogWriter vlog("PromptWindow");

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

static const UINT WM_PROMPT_UPDATE = WM_APP + 1;
static const UINT WM_PROMPT_ANNOUNCE = WM_APP + 2;

enum {
  TIMER_TICK = 1,      // the notice's bar
  TIMER_BUSY = 2,      // "the user is choosing", said every second
  TIMER_DECIDE = 3     // a moment for the prompt to arrive before a notice
};

// Sizes in DIPs
static const int Width = 380;
static const int Pad = 14;
static const int HeaderHeight = 28;
static const int Margin = 16;       // from the screen's edge
static const int CardPad = 14;
static const int Gap = 10;
static const int ButtonHeight = 30;
static const int ButtonWidth = 96;
static const int ControlHeight = 28;
static const int BarHeight = 4;
static const int LineHeight = 18;
static const int CustomHoldMs = 20000;    // a custom period counts as being set

// Child control ids: per row, Base + row * Stride + one of these
static const int IdBase = 2000;
static const int IdStride = 10;
enum { IdPeriod, IdApprove, IdRefuse, IdHours, IdMinutes };
static const int IdRefuseAll = 1999;
static const int IdDisconnect = 1998;

static const int periods[] = {15, 30, 45, 60, 120, 180, 240};
static const wchar_t* periodNames[] = {
  L"15 minutes", L"30 minutes", L"45 minutes", L"1 hour", L"2 hours",
  L"3 hours", L"4 hours", L"Custom\x2026"
};
static const int CustomIndex = 7;

// The colours of the light and the dark setting
struct Palette {
  bool dark;
  COLORREF bg, card, border, text, muted, accent, onAccent, hover, track;
  COLORREF control;     // the outline of the approval list, lighter than a card's
};

static Palette readPalette()
{
  DWORD light = 1, size = sizeof(light);
  RegGetValueW(HKEY_CURRENT_USER,
               L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\"
               L"Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD,
               nullptr, &light, &size);
  Palette p;
  p.dark = light == 0;
  if (p.dark) {
    p.bg = RGB(0x20, 0x20, 0x20);
    p.card = RGB(0x2b, 0x2b, 0x2b);
    p.border = RGB(0x45, 0x45, 0x45);
    p.text = RGB(0xf0, 0xf0, 0xf0);
    p.muted = RGB(0xa8, 0xa8, 0xa8);
    p.accent = RGB(0x60, 0xcd, 0xff);
    p.onAccent = RGB(0x00, 0x00, 0x00);
    p.hover = RGB(0x37, 0x37, 0x37);
    p.track = RGB(0x46, 0x46, 0x46);
    p.control = RGB(0x9a, 0x9a, 0x9a);
  } else {
    p.bg = RGB(0xf3, 0xf3, 0xf3);
    p.card = RGB(0xff, 0xff, 0xff);
    p.border = RGB(0xe0, 0xe0, 0xe0);
    p.text = Ink;
    p.muted = RGB(0x60, 0x60, 0x60);
    p.accent = RGB(0x00, 0x67, 0xc0);
    p.onAccent = RGB(0xff, 0xff, 0xff);
    p.hover = RGB(0xe8, 0xe8, 0xe8);
    p.track = RGB(0xe0, 0xe0, 0xe0);
    p.control = RGB(0x8a, 0x8a, 0x8a);
  }
  return p;
}

struct Row {
  Prompt prompt;
  HWND period, hours, minutes, hoursUd, minutesUd, approve, refuse;
  bool answered;
  bool dropOpen;        // the approval list is open
  ULONGLONG touched;    // the last time a period was chosen or set
  int total;            // the most seconds the countdown showed
  // Layout, in pixels: top and height of the card in the list, and the
  // positions inside it
  int top, height, statusH, barY, periodY, buttonY;
};

struct PromptWindow::Impl {
  Handler* handler;

  // Shared, under lock
  std::mutex lock;
  std::condition_variable ready;
  bool started = false;
  HWND hwnd = nullptr;
  int pendingMinutes = 60;
  std::vector<Prompt> pending;
  std::vector<Session> pendingSessions;
  bool announceWanted = false;
  int announceWantedSeconds = 0;
  int announceSeconds = 5;

  // The prompt's thread only
  HWND host = nullptr, refuseAll = nullptr, disconnect = nullptr;
  int defaultMinutes = 60;
  std::vector<Row> rows;
  std::vector<Session> sessions;
  bool announcing = false;
  ULONGLONG announceStart = 0;
  int announceTotal = 1;
  int scrollPos = 0, contentHeight = 0, viewHeight = 0;
  UINT dpi = 96;
  HFONT font = nullptr, bold = nullptr, smallFont = nullptr;   // smallFont: unused, kept for the next look
  Palette pal;
  HBRUSH bgBrush = nullptr, cardBrush = nullptr;
  RECT closeRect = {};
};

typedef PromptWindow::Impl Impl;

static int px(Impl* im, int dip)
{
  return scale(dip, im->dpi);
}

static LRESULT CALLBACK comboSubclass(HWND hwnd, UINT msg, WPARAM wParam,
                                      LPARAM lParam, UINT_PTR id,
                                      DWORD_PTR ref);

static std::wstring statusText(const Prompt& p)
{
  wchar_t buf[160];

  if (p.expiring) {
    swprintf(buf, 160, L"Approval ends in %d:%02d. Approve to renew it.",
             p.secondsLeft / 60, p.secondsLeft % 60);
  } else if (p.require) {
    swprintf(buf, 160, L"Asks to view and control this computer. Waiting "
             L"for your answer: %d s", p.secondsLeft);
  } else {
    swprintf(buf, 160, L"Can see the screen now, and gets control in %d s "
             L"unless you refuse.", p.secondsLeft);
  }
  std::wstring s = buf;
  if (p.connections > 1)
    s += L" (" + std::to_wstring(p.connections) + L" connections)";
  if (p.held)
    s += L" Paused while you choose.";
  else if (p.paused)
    s += L" Paused while a Windows prompt is showing.";
  return s;
}

static bool customChosen(const Row& r)
{
  return r.period &&
         (SendMessage(r.period, CB_GETCURSEL, 0, 0) == CustomIndex);
}

// A list that is open, or a custom period set within the last 20 s: the
// countdown waits. Longer than that and the user has gone away.
static bool working(const Row& r)
{
  if (r.answered || r.prompt.expiring)
    return false;
  if (r.dropOpen)
    return true;
  return customChosen(r) && r.touched && (GetTickCount64() - r.touched <
                                           (ULONGLONG)CustomHoldMs);
}

static std::vector<uint64_t> busyIds(const Impl* im)
{
  std::vector<uint64_t> ids;
  for (const Row& r : im->rows) {
    if (working(r))
      ids.push_back(r.prompt.id);
  }
  return ids;
}

static void tellBusy(Impl* im)
{
  std::vector<uint64_t> ids = busyIds(im);
  if (!ids.empty())
    im->handler->promptBusy(ids);
}

static void destroyRow(Row& r)
{
  for (HWND w : {r.period, r.hours, r.minutes, r.hoursUd, r.minutesUd,
                 r.approve, r.refuse}) {
    if (w)
      DestroyWindow(w);
  }
}

static HWND child(Impl* im, HWND parent, const wchar_t* cls,
                  const wchar_t* text, DWORD style, int id)
{
  HWND w = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                           0, 0, 10, 10, parent, (HMENU)(INT_PTR)id,
                           GetModuleHandle(nullptr), nullptr);
  SendMessage(w, WM_SETFONT, (WPARAM)im->font, TRUE);
  return w;
}

static void darkControl(Impl* im, HWND w)
{
  // The dark look of the list and the number boxes, where Windows has it
  typedef HRESULT (WINAPI *Fn)(HWND, LPCWSTR, LPCWSTR);
  static HMODULE ux = LoadLibraryExA("uxtheme.dll", nullptr,
                                     LOAD_LIBRARY_SEARCH_SYSTEM32);
  static Fn fn = ux ? (Fn)(void*)GetProcAddress(ux, "SetWindowTheme")
                    : nullptr;
  if (im->pal.dark && fn)
    fn(w, L"DarkMode_CFD", nullptr);
}

static HWND makeNumber(Impl* im, Row& r, int id, int max, int step, int start,
                       HWND* updown)
{
  HWND edit = child(im, im->host, L"EDIT", L"", ES_NUMBER | ES_CENTER |
                    ES_READONLY | WS_BORDER, id);
  *updown = CreateWindowExW(0, UPDOWN_CLASSW, L"", WS_CHILD | WS_VISIBLE |
                            UDS_SETBUDDYINT | UDS_ALIGNRIGHT |
                            UDS_NOTHOUSANDS, 0, 0, 0, 0, im->host, nullptr,
                            GetModuleHandle(nullptr), nullptr);
  SendMessage(*updown, UDM_SETBUDDY, (WPARAM)edit, 0);
  SendMessage(*updown, UDM_SETRANGE32, 0, max);
  UDACCEL accel = {0, (UINT)step};
  SendMessage(*updown, UDM_SETACCEL, 1, (LPARAM)&accel);
  SendMessage(*updown, UDM_SETPOS32, 0, start);
  darkControl(im, edit);
  (void)r;
  return edit;
}

static void makeRow(Impl* im, Row& r, int index)
{
  int base = IdBase + index * IdStride;

  r.period = r.hours = r.minutes = r.hoursUd = r.minutesUd = nullptr;
  if (r.prompt.require) {
    // Drawn by us (drawCombo): the same colours in the light and the dark
    r.period = child(im, im->host, L"COMBOBOX", L"", CBS_DROPDOWNLIST |
                     CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
                     base + IdPeriod);
    SendMessage(r.period, CB_SETITEMHEIGHT, (WPARAM)-1, px(im, 20));
    SendMessage(r.period, CB_SETITEMHEIGHT, 0, px(im, 24));
    SetWindowSubclass(r.period, comboSubclass, 1, (DWORD_PTR)im);
    int select = CustomIndex;
    for (int i = 0; i <= CustomIndex; i++) {
      SendMessageW(r.period, CB_ADDSTRING, 0, (LPARAM)periodNames[i]);
      if ((i < CustomIndex) && (periods[i] == im->defaultMinutes))
        select = i;
    }
    SendMessage(r.period, CB_SETCURSEL, select, 0);
    r.hours = makeNumber(im, r, base + IdHours, 24, 1,
                         select == CustomIndex ? im->defaultMinutes / 60 : 1,
                         &r.hoursUd);
    r.minutes = makeNumber(im, r, base + IdMinutes, 55, 5,
                           select == CustomIndex ?
                           (im->defaultMinutes % 60) / 5 * 5 : 0,
                           &r.minutesUd);
  }
  r.approve = child(im, im->host, L"BUTTON", L"Approve", BS_OWNERDRAW,
                    base + IdApprove);
  r.refuse = child(im, im->host, L"BUTTON", L"Refuse", BS_OWNERDRAW,
                   base + IdRefuse);
  r.answered = false;
  r.dropOpen = false;
  r.touched = 0;
  r.total = 0;
}

static int chosenMinutes(const Row& r)
{
  if (!r.period)
    return 0;
  int i = (int)SendMessage(r.period, CB_GETCURSEL, 0, 0);
  if ((i >= 0) && (i < CustomIndex))
    return periods[i];

  wchar_t h[8] = L"", m[8] = L"";
  GetWindowTextW(r.hours, h, 8);
  GetWindowTextW(r.minutes, m, 8);
  int minutes = _wtoi(h) * 60 + _wtoi(m);
  if (minutes < 1)
    minutes = 1;
  if (minutes > MaxApprovalMinutes)
    minutes = MaxApprovalMinutes;
  return minutes;
}

static void wakeDisplay()
{
  // A prompt nobody can see would let the timer decide (R4)
  SetThreadExecutionState(ES_DISPLAY_REQUIRED);
  PostMessage(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, (LPARAM)-1);
}

// Fonts and brushes for the current DPI and colours
static void makeResources(Impl* im)
{
  if (im->font)
    DeleteObject(im->font);
  if (im->bold)
    DeleteObject(im->bold);
  if (im->smallFont)
    DeleteObject(im->smallFont);
  if (im->bgBrush)
    DeleteObject(im->bgBrush);
  if (im->cardBrush)
    DeleteObject(im->cardBrush);
  im->font = makeFont(im->dpi, 9, false);
  im->bold = makeFont(im->dpi, 10, true);
  im->smallFont = makeFont(im->dpi, 9, false);
  im->pal = readPalette();
  im->bgBrush = CreateSolidBrush(im->pal.bg);
  im->cardBrush = CreateSolidBrush(im->pal.card);
}

static std::vector<TextRun> noticeRuns(Impl* im)
{
  return notificationText(im->sessions, 4);
}

// The height of a status text of a given width, in pixels
static int textHeight(Impl* im, HDC dc, const std::wstring& text, int width)
{
  RECT rc = {0, 0, width, 0};
  HGDIOBJ old = SelectObject(dc, im->font);
  DrawTextW(dc, text.c_str(), -1, &rc, DT_LEFT | DT_WORDBREAK | DT_CALCRECT);
  SelectObject(dc, old);
  return rc.bottom - rc.top;
}

// Where everything in a row goes, for a card this wide
static void layoutRow(Impl* im, HDC dc, Row& r, int cardWidth)
{
  int inner = cardWidth - 2 * px(im, CardPad);
  r.statusH = textHeight(im, dc, statusText(r.prompt), inner);
  int y = px(im, CardPad) + px(im, 20) + px(im, 18) + px(im, 4);
  y += r.statusH + px(im, 8);
  r.barY = y;
  y += px(im, BarHeight) + px(im, Gap);
  if (r.period) {
    r.periodY = y;
    y += px(im, ControlHeight) + px(im, Gap);
  }
  r.buttonY = y;
  r.height = y + px(im, ButtonHeight) + px(im, CardPad);
}

static void relayout(Impl* im);

// Tells the window manager how to draw: round corners on Windows 11
static void roundCorners(HWND hwnd)
{
  typedef HRESULT (WINAPI *Fn)(HWND, DWORD, LPCVOID, DWORD);
  static HMODULE dwm = LoadLibraryExA("dwmapi.dll", nullptr,
                                      LOAD_LIBRARY_SEARCH_SYSTEM32);
  static Fn fn = dwm ? (Fn)(void*)GetProcAddress(dwm, "DwmSetWindowAttribute")
                     : nullptr;
  if (fn) {
    DWORD round = 2;    // DWMWCP_ROUND
    fn(hwnd, 33, &round, sizeof(round));   // DWMWA_WINDOW_CORNER_PREFERENCE
  }
}

static void startNotice(Impl* im, int seconds)
{
  if (seconds <= 0 || im->sessions.empty() || !im->rows.empty())
    return;
  im->announcing = true;
  im->announceStart = GetTickCount64();
  im->announceTotal = seconds * 1000;
  SetTimer(im->hwnd, TIMER_TICK, 50, nullptr);
  relayout(im);
}

static void endNotice(Impl* im)
{
  KillTimer(im->hwnd, TIMER_TICK);
  im->announcing = false;
  relayout(im);
}

// Sizes and places the window and everything in it for what is showing:
// the questions if there are any, else the notice, else nothing
static void relayout(Impl* im)
{
  bool asking = !im->rows.empty();
  bool notice = !asking && im->announcing && !im->sessions.empty();

  // An open approval list closes when its combo box is moved, and raising
  // the prompt would cover it. Opening it asks the server to pause the
  // countdown, so an update arrives at once: only repaint until the list
  // closes (CBN_CLOSEUP lays everything out again)
  for (const Row& r : im->rows) {
    if (r.dropOpen) {
      InvalidateRect(im->hwnd, nullptr, FALSE);
      InvalidateRect(im->host, nullptr, FALSE);
      return;
    }
  }

  if (!asking && !notice) {
    ShowWindow(im->hwnd, SW_HIDE);
    KillTimer(im->hwnd, TIMER_BUSY);
    if (im->refuseAll) {
      DestroyWindow(im->refuseAll);
      im->refuseAll = nullptr;
    }
    ShowWindow(im->disconnect, SW_HIDE);
    ShowWindow(im->host, SW_HIDE);
    return;
  }

  RECT work;
  SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
  int maxHeight = work.bottom - work.top - 2 * px(im, Margin);
  int w = px(im, Width), pad = px(im, Pad);
  int header = px(im, HeaderHeight), gap = px(im, Gap);
  HDC dc = GetDC(im->hwnd);
  int h;

  if (asking) {
    bool many = im->rows.size() > 1;
    if (many && !im->refuseAll)
      im->refuseAll = child(im, im->hwnd, L"BUTTON", L"Refuse all",
                            BS_OWNERDRAW, IdRefuseAll);
    else if (!many && im->refuseAll) {
      DestroyWindow(im->refuseAll);
      im->refuseAll = nullptr;
    }
    int footer = im->refuseAll ? gap + px(im, ButtonHeight) : 0;
    int fixed = pad + header + gap + footer + pad;
    int hostW = w - 2 * pad;
    int sb = GetSystemMetrics(SM_CXVSCROLL);

    auto content = [&](int cardW) {
      int y = 0;
      for (Row& r : im->rows) {
        layoutRow(im, dc, r, cardW);
        r.top = y;
        y += r.height + gap;
      }
      return y > 0 ? y - gap : 0;
    };
    im->contentHeight = content(hostW);
    im->viewHeight = im->contentHeight;
    if (fixed + im->viewHeight > maxHeight) {
      // More than the screen holds: the list scrolls, a scroll bar wide
      hostW -= sb;
      im->contentHeight = content(hostW);
      im->viewHeight = maxHeight - fixed;
      if (im->viewHeight < px(im, 120))
        im->viewHeight = px(im, 120);
    }
    bool scrolls = im->contentHeight > im->viewHeight;
    int maxPos = im->contentHeight - im->viewHeight;
    if (im->scrollPos > maxPos)
      im->scrollPos = maxPos > 0 ? maxPos : 0;
    h = fixed + im->viewHeight;

    ShowWindow(im->host, SW_SHOWNA);
    ShowWindow(im->disconnect, SW_HIDE);
    int hostFull = hostW + (scrolls ? sb : 0);
    SetWindowPos(im->host, nullptr, pad, pad + header + gap, hostFull,
                 im->viewHeight, SWP_NOZORDER | SWP_NOACTIVATE);
    SCROLLINFO si = {};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = im->contentHeight - 1;
    si.nPage = im->viewHeight;
    si.nPos = im->scrollPos;
    SetScrollInfo(im->host, SB_VERT, &si, TRUE);
    ShowScrollBar(im->host, SB_VERT, scrolls);

    // The rows' controls, relative to the list
    int cp = px(im, CardPad), bw = px(im, ButtonWidth), bh = px(im, ButtonHeight);
    int ch = px(im, ControlHeight), g = px(im, 8);
    for (Row& r : im->rows) {
      int top = r.top - im->scrollPos;
      // Refuse, then Approve at the right edge (as on Linux)
      MoveWindow(r.approve, hostW - cp - bw, top + r.buttonY, bw, bh, TRUE);
      MoveWindow(r.refuse, hostW - cp - 2 * bw - g, top + r.buttonY, bw, bh,
                 TRUE);
      if (r.period) {
        MoveWindow(r.period, cp, top + r.periodY, px(im, 150), px(im, 220),
                   TRUE);
        bool custom = customChosen(r);
        int ew = px(im, 56);
        int x1 = cp + px(im, 150) + g;
        MoveWindow(r.hours, x1, top + r.periodY, ew, ch, TRUE);
        MoveWindow(r.minutes, x1 + ew + px(im, 26), top + r.periodY, ew, ch,
                   TRUE);
        ShowWindow(r.hours, custom ? SW_SHOWNA : SW_HIDE);
        ShowWindow(r.minutes, custom ? SW_SHOWNA : SW_HIDE);
        ShowWindow(r.hoursUd, custom ? SW_SHOWNA : SW_HIDE);
        ShowWindow(r.minutesUd, custom ? SW_SHOWNA : SW_HIDE);
        if (custom) {
          SendMessage(r.hoursUd, UDM_SETBUDDY, (WPARAM)r.hours, 0);
          SendMessage(r.minutesUd, UDM_SETBUDDY, (WPARAM)r.minutes, 0);
        }
      }
      EnableWindow(r.approve, !r.answered);
      EnableWindow(r.refuse, !r.answered);
    }
    if (im->refuseAll)
      MoveWindow(im->refuseAll, w - pad - px(im, 110),
                 pad + header + gap + im->viewHeight + gap, px(im, 110),
                 px(im, ButtonHeight), TRUE);
    SetTimer(im->hwnd, TIMER_BUSY, 1000, nullptr);
  } else {
    // The notice: who is connected, a bar, Disconnect
    std::vector<TextRun> runs = noticeRuns(im);
    std::vector<Piece> pieces;
    int used;
    HGDIOBJ old = SelectObject(dc, im->font);
    int lines = layout(dc, runs, w - 2 * pad, true, px(im, 19), &pieces,
                       &used);
    SelectObject(dc, old);
    int bodyH = lines * px(im, 19);
    h = pad + header + gap + bodyH + gap + px(im, BarHeight) + gap +
        px(im, ButtonHeight) + pad;
    ShowWindow(im->host, SW_HIDE);
    if (im->refuseAll) {
      DestroyWindow(im->refuseAll);
      im->refuseAll = nullptr;
    }
    KillTimer(im->hwnd, TIMER_BUSY);
    SetWindowTextW(im->disconnect, im->sessions.size() > 1 ?
                   L"Disconnect\x2026" : L"Disconnect");
    int bw = px(im, ButtonWidth) + px(im, 14);
    SetWindowPos(im->disconnect, nullptr, w - pad - bw,
                 h - pad - px(im, ButtonHeight), bw, px(im, ButtonHeight),
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  }
  ReleaseDC(im->hwnd, dc);

  int close = px(im, 24);
  im->closeRect = {w - close - px(im, 8), px(im, 8), w - px(im, 8),
                   px(im, 8) + close};
  SetWindowPos(im->hwnd, HWND_TOPMOST, work.right - w - px(im, Margin),
               work.bottom - h - px(im, Margin), w, h,
               SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(im->hwnd, nullptr, TRUE);
  InvalidateRect(im->host, nullptr, TRUE);
}

static void apply(Impl* im, int defaultMinutes,
                  const std::vector<Prompt>& prompts,
                  const std::vector<Session>& sessions)
{
  im->defaultMinutes = defaultMinutes;
  bool wasAsking = !im->rows.empty();
  im->sessions = sessions;

  if (prompts.empty()) {
    for (Row& r : im->rows)
      destroyRow(r);
    im->rows.clear();
    im->scrollPos = 0;
    // Answered, and someone is in: the same window says so
    int seconds;
    {
      const std::lock_guard<std::mutex> a(im->lock);
      seconds = im->announceSeconds;
    }
    if (wasAsking && !im->sessions.empty() && seconds > 0) {
      startNotice(im, seconds);
      return;
    }
    relayout(im);
    return;
  }

  // A question says it all: no notice beside it
  if (im->announcing) {
    KillTimer(im->hwnd, TIMER_TICK);
    im->announcing = false;
  }

  // Keep the rows (and what the user picked) of prompts still there
  std::vector<Row> rows;
  bool someoneNew = false;
  for (const Prompt& p : prompts) {
    bool found = false;
    for (Row& r : im->rows) {
      if (r.prompt.id == p.id) {
        r.prompt = p;
        if (p.secondsLeft > r.total)
          r.total = p.secondsLeft;
        rows.push_back(r);
        r.period = r.hours = r.minutes = r.hoursUd = r.minutesUd =
          r.approve = r.refuse = nullptr;
        found = true;
        break;
      }
    }
    if (!found) {
      Row r = {};
      r.prompt = p;
      rows.push_back(r);
      someoneNew = true;
    }
  }
  for (Row& r : im->rows)
    destroyRow(r);
  im->rows = rows;

  // Control ids follow the rows' positions
  for (size_t i = 0; i < im->rows.size(); i++) {
    Row& r = im->rows[i];
    int base = IdBase + (int)i * IdStride;
    if (!r.approve) {
      makeRow(im, r, (int)i);
      r.total = r.prompt.secondsLeft;
    } else {
      if (r.period)
        SetWindowLongPtr(r.period, GWLP_ID, base + IdPeriod);
      if (r.hours)
        SetWindowLongPtr(r.hours, GWLP_ID, base + IdHours);
      if (r.minutes)
        SetWindowLongPtr(r.minutes, GWLP_ID, base + IdMinutes);
      SetWindowLongPtr(r.approve, GWLP_ID, base + IdApprove);
      SetWindowLongPtr(r.refuse, GWLP_ID, base + IdRefuse);
    }
  }

  relayout(im);
  if (someoneNew)
    wakeDisplay();
}

// -=- Drawing

static void drawRoundRect(HDC dc, const RECT& rc, int radius, COLORREF fill,
                          COLORREF line)
{
  HBRUSH brush = CreateSolidBrush(fill);
  HPEN pen = CreatePen(PS_SOLID, 1, line);
  HGDIOBJ ob = SelectObject(dc, brush);
  HGDIOBJ op = SelectObject(dc, pen);
  RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius, radius);
  SelectObject(dc, op);
  SelectObject(dc, ob);
  DeleteObject(pen);
  DeleteObject(brush);
}

static void drawBar(Impl* im, HDC dc, int x, int y, int width, int fraction)
{
  int h = px(im, BarHeight);
  RECT track = {x, y, x + width, y + h};
  drawRoundRect(dc, track, h, im->pal.track, im->pal.track);
  int fill = (int)((long long)width * fraction / 1000);
  if (fill > 0) {
    RECT bar = {x, y, x + (fill < h ? h : fill), y + h};
    drawRoundRect(dc, bar, h, im->pal.accent, im->pal.accent);
  }
}

// The approval list: the closed box and the items of the open list
// The button at the right of the closed list, which Windows draws itself:
// painted over after it, in our colours, with the chevron
static LRESULT CALLBACK comboSubclass(HWND hwnd, UINT msg, WPARAM wParam,
                                      LPARAM lParam, UINT_PTR, DWORD_PTR ref)
{
  LRESULT result = DefSubclassProc(hwnd, msg, wParam, lParam);
  if ((msg == WM_PAINT) || (msg == WM_ERASEBKGND)) {
    Impl* im = (Impl*)ref;
    HDC dc = GetDC(hwnd);
    RECT rc, btn;
    GetClientRect(hwnd, &rc);
    int w = GetSystemMetrics(SM_CXVSCROLL);
    btn = {rc.right - w, rc.top, rc.right, rc.bottom};
    FillRect(dc, &btn, im->cardBrush);
    // The seam between the field and the button
    RECT seam = {btn.left - 3, rc.top + 1, btn.left, rc.bottom - 1};
    FillRect(dc, &seam, im->cardBrush);
    HBRUSH line = CreateSolidBrush(im->pal.control);
    FrameRect(dc, &btn, line);
    // The control's own light frame, around the whole box
    FrameRect(dc, &rc, line);
    InflateRect(&rc, -1, -1);
    HBRUSH inner = CreateSolidBrush(im->pal.card);
    FrameRect(dc, &rc, inner);
    DeleteObject(inner);
    DeleteObject(line);
    int x = (btn.left + btn.right) / 2, y = (btn.top + btn.bottom) / 2;
    int a = px(im, 3);
    HPEN pen = CreatePen(PS_SOLID, 1, im->pal.text);
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, x - a, y - a / 2, nullptr);
    LineTo(dc, x, y + a / 2 + 1);
    LineTo(dc, x + a + 1, y - a / 2 - 1);
    SelectObject(dc, op);
    DeleteObject(pen);
    ReleaseDC(hwnd, dc);
  }
  return result;
}

static void drawCombo(Impl* im, DRAWITEMSTRUCT* d)
{
  bool field = d->itemState & ODS_COMBOBOXEDIT;
  bool selected = (d->itemState & ODS_SELECTED) && !field;
  RECT rc = d->rcItem;

  if (field) {
    FillRect(d->hDC, &rc, im->cardBrush);
    HBRUSH line = CreateSolidBrush(im->pal.control);
    FrameRect(d->hDC, &rc, line);
    DeleteObject(line);
  } else {
    HBRUSH fill = CreateSolidBrush(selected ? im->pal.accent : im->pal.card);
    FillRect(d->hDC, &rc, fill);
    DeleteObject(fill);
  }

  wchar_t label[64] = L"";
  if ((int)d->itemID >= 0)
    SendMessageW(d->hwndItem, CB_GETLBTEXT, d->itemID, (LPARAM)label);
  SetBkMode(d->hDC, TRANSPARENT);
  SetTextColor(d->hDC, selected ? im->pal.onAccent : im->pal.text);
  RECT text = {rc.left + px(im, 6), rc.top, rc.right - px(im, 22), rc.bottom};
  HGDIOBJ old = SelectObject(d->hDC, im->font);
  DrawTextW(d->hDC, label, -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
  SelectObject(d->hDC, old);
}

static void drawButton(Impl* im, DRAWITEMSTRUCT* d)
{
  bool accent = (d->CtlID % IdStride == IdApprove) && (d->CtlID >= (UINT)IdBase);
  bool pressed = d->itemState & ODS_SELECTED;
  bool disabled = d->itemState & ODS_DISABLED;
  COLORREF fill = accent ? im->pal.accent : im->pal.card;
  COLORREF line = accent ? im->pal.accent : im->pal.border;
  COLORREF text = accent ? im->pal.onAccent : im->pal.text;
  if (pressed)
    fill = accent ? im->pal.accent : im->pal.hover;
  if (disabled) {
    fill = im->pal.hover;
    line = im->pal.border;
    text = im->pal.muted;
  }

  // The background behind the rounded corners: the card's, or the window's
  FillRect(d->hDC, &d->rcItem,
           GetParent(d->hwndItem) == im->host ? im->cardBrush : im->bgBrush);
  RECT rc = d->rcItem;
  drawRoundRect(d->hDC, rc, px(im, 8), fill, line);

  wchar_t label[64];
  GetWindowTextW(d->hwndItem, label, 64);
  SetBkMode(d->hDC, TRANSPARENT);
  SetTextColor(d->hDC, text);
  HGDIOBJ old = SelectObject(d->hDC, accent ? im->bold : im->font);
  DrawTextW(d->hDC, label, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
  SelectObject(d->hDC, old);
}

// The rows' cards, inside the list
static void paintHost(Impl* im, HDC dc)
{
  RECT rc;
  GetClientRect(im->host, &rc);
  FillRect(dc, &rc, im->bgBrush);
  SetBkMode(dc, TRANSPARENT);

  int cp = px(im, CardPad);
  int cardW = rc.right;
  for (Row& r : im->rows) {
    int top = r.top - im->scrollPos;
    if (top + r.height < 0 || top > rc.bottom)
      continue;
    RECT card = {0, top, cardW, top + r.height};
    drawRoundRect(dc, card, px(im, 10), im->pal.card, im->pal.border);

    const Prompt& p = r.prompt;
    std::wstring name = p.who.user.empty() ? L"Unknown Remote User" :
                        widen(p.who.user);
    HGDIOBJ old = SelectObject(dc, im->bold);
    SetTextColor(dc, im->pal.text);
    TextOutW(dc, cp, top + cp, name.c_str(), (int)name.size());
    SelectObject(dc, im->font);
    SetTextColor(dc, im->pal.muted);
    std::wstring addr = widen(p.who.address);
    TextOutW(dc, cp, top + cp + px(im, 20), addr.c_str(), (int)addr.size());

    std::wstring status = statusText(p);
    RECT text = {cp, top + cp + px(im, 20) + px(im, 18) + px(im, 4),
                 cardW - cp, top + r.barY - px(im, 4)};
    DrawTextW(dc, status.c_str(), -1, &text, DT_LEFT | DT_WORDBREAK);

    // The countdown
    int frac = r.total > 0 ? (int)(1000LL * p.secondsLeft / r.total) : 0;
    drawBar(im, dc, cp, top + r.barY, cardW - 2 * cp, frac);

    if (r.period) {
      SetTextColor(dc, im->pal.muted);
      if (customChosen(r)) {
        int ew = px(im, 56);
        int x1 = cp + px(im, 150) + px(im, 8);
        int y = top + r.periodY + px(im, 6);
        TextOutW(dc, x1 + ew + px(im, 2), y, L"h", 1);
        TextOutW(dc, x1 + 2 * ew + px(im, 26) + px(im, 2), y, L"m", 1);
      }
    }
    SelectObject(dc, old);
  }
}

static void paintMain(Impl* im, HDC dc)
{
  RECT rc;
  GetClientRect(im->hwnd, &rc);
  FillRect(dc, &rc, im->bgBrush);
  HBRUSH border = CreateSolidBrush(im->pal.border);
  FrameRect(dc, &rc, border);
  DeleteObject(border);
  SetBkMode(dc, TRANSPARENT);

  int pad = px(im, Pad);
  bool asking = !im->rows.empty();

  // A red dot, what this is, and (on the notice) a close button
  drawDot(dc, pad + px(im, 5), pad + px(im, 11), px(im, 5));
  HGDIOBJ old = SelectObject(dc, im->bold);
  SetTextColor(dc, im->pal.text);
  const wchar_t* title = asking ? L"Remote access request" : L"HeraldVNC";
  TextOutW(dc, pad + px(im, 18), pad + px(im, 2), title,
           (int)wcslen(title));
  SelectObject(dc, old);

  if (!asking && im->announcing) {
    old = SelectObject(dc, im->font);
    SetTextColor(dc, im->pal.muted);
    DrawTextW(dc, L"\x2715", -1, &im->closeRect,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, old);

    std::vector<TextRun> runs = noticeRuns(im);
    std::vector<Piece> pieces;
    int used;
    int lh = px(im, 19);
    old = SelectObject(dc, im->font);
    int lines = layout(dc, runs, rc.right - 2 * pad, true, lh, &pieces, &used);
    int top = pad + px(im, HeaderHeight) + px(im, Gap);
    drawPieces(dc, pieces, pad, top, im->pal.text,
               im->pal.dark ? RedOnNavy : Red);
    SelectObject(dc, old);

    // The bar drains over the time the notice stays
    long long left = (long long)im->announceTotal -
                     (long long)(GetTickCount64() - im->announceStart);
    int frac = left <= 0 ? 0 : (int)(1000LL * left / im->announceTotal);
    int barY = top + lines * lh + px(im, Gap);
    drawBar(im, dc, pad, barY, rc.right - 2 * pad, frac);
  }
}

// A menu to choose whom to disconnect, or the one connection at once
static void disconnectFrom(Impl* im, POINT at)
{
  if (im->sessions.empty())
    return;
  if (im->sessions.size() == 1) {
    im->handler->disconnectSession(im->sessions[0].id);
    endNotice(im);
    return;
  }

  HMENU menu = CreatePopupMenu();
  for (size_t i = 0; i < im->sessions.size(); i++) {
    const Session& s = im->sessions[i];
    std::wstring item = L"Disconnect " + widen(displayName(s)) + L" at " +
                        widen(s.address);
    AppendMenuW(menu, MF_STRING, 1000 + (UINT)i, item.c_str());
  }
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, 999, L"Disconnect all");
  SetForegroundWindow(im->hwnd);
  int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY |
                           TPM_RIGHTBUTTON, at.x, at.y, 0, im->hwnd, nullptr);
  PostMessage(im->hwnd, WM_NULL, 0, 0);
  DestroyMenu(menu);

  if (cmd == 999)
    im->handler->disconnectAllSessions();
  else if ((cmd >= 1000) && ((size_t)(cmd - 1000) < im->sessions.size()))
    im->handler->disconnectSession(im->sessions[cmd - 1000].id);
}

// What a click on one of the rows' controls means
static bool rowCommand(Impl* im, WPARAM wParam)
{
  int id = LOWORD(wParam);
  if (id < IdBase)
    return false;
  size_t row = (id - IdBase) / IdStride;
  int what = (id - IdBase) % IdStride;
  if (row >= im->rows.size())
    return false;
  Row& r = im->rows[row];
  UINT code = HIWORD(wParam);

  if (what == IdPeriod) {
    if (code == CBN_DROPDOWN) {
      r.dropOpen = true;
      tellBusy(im);
    } else if (code == CBN_CLOSEUP) {
      r.dropOpen = false;
      relayout(im);
    } else if (code == CBN_SELCHANGE) {
      r.touched = GetTickCount64();
      relayout(im);
      tellBusy(im);
    }
    return true;
  }
  if (((what == IdHours) || (what == IdMinutes)) && (code == EN_CHANGE)) {
    r.touched = GetTickCount64();
    tellBusy(im);
    return true;
  }
  if (((what == IdApprove) || (what == IdRefuse)) && !r.answered) {
    r.answered = true;
    im->handler->answerPrompt(r.prompt.id, what == IdApprove,
                              what == IdApprove ? chosenMinutes(r) : 0);
    EnableWindow(r.approve, FALSE);
    EnableWindow(r.refuse, FALSE);
    return true;
  }
  return false;
}

static void scrollTo(Impl* im, int pos)
{
  int maxPos = im->contentHeight - im->viewHeight;
  if (pos > maxPos)
    pos = maxPos;
  if (pos < 0)
    pos = 0;
  if (pos == im->scrollPos)
    return;
  im->scrollPos = pos;
  relayout(im);
}

static LRESULT CALLBACK hostProc(HWND hwnd, UINT msg, WPARAM wParam,
                                 LPARAM lParam)
{
  Impl* im = (Impl*)GetWindowLongPtr(hwnd, GWLP_USERDATA);

  switch (msg) {
  case WM_NCCREATE:
    SetWindowLongPtr(hwnd, GWLP_USERDATA,
                     (LONG_PTR)((CREATESTRUCT*)lParam)->lpCreateParams);
    break;

  case WM_ERASEBKGND:
    return 1;

  case WM_PAINT:
    {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      paintHost(im, dc);
      EndPaint(hwnd, &ps);
      return 0;
    }

  case WM_DRAWITEM:
    if (((DRAWITEMSTRUCT*)lParam)->CtlType == ODT_COMBOBOX)
      drawCombo(im, (DRAWITEMSTRUCT*)lParam);
    else
      drawButton(im, (DRAWITEMSTRUCT*)lParam);
    return TRUE;

  case WM_MEASUREITEM:
    if (((MEASUREITEMSTRUCT*)lParam)->CtlType == ODT_COMBOBOX) {
      ((MEASUREITEMSTRUCT*)lParam)->itemHeight = px(im, 24);
      return TRUE;
    }
    break;

  case WM_COMMAND:
    if (rowCommand(im, wParam))
      return 0;
    break;

  case WM_CTLCOLOREDIT:
  case WM_CTLCOLORSTATIC:
  case WM_CTLCOLORLISTBOX:
    {
      HDC dc = (HDC)wParam;
      SetTextColor(dc, im->pal.text);
      SetBkColor(dc, im->pal.card);
      return (LRESULT)im->cardBrush;
    }

  case WM_VSCROLL:
    {
      SCROLLINFO si = {};
      si.cbSize = sizeof(si);
      si.fMask = SIF_ALL;
      GetScrollInfo(hwnd, SB_VERT, &si);
      int pos = si.nPos;
      switch (LOWORD(wParam)) {
      case SB_LINEUP: pos -= px(im, 30); break;
      case SB_LINEDOWN: pos += px(im, 30); break;
      case SB_PAGEUP: pos -= si.nPage; break;
      case SB_PAGEDOWN: pos += si.nPage; break;
      case SB_THUMBTRACK:
      case SB_THUMBPOSITION: pos = si.nTrackPos; break;
      }
      scrollTo(im, pos);
      return 0;
    }

  case WM_MOUSEWHEEL:
    scrollTo(im, im->scrollPos - (short)HIWORD(wParam) * px(im, 60) / 120);
    return 0;

  case WM_MOUSEACTIVATE:
    return MA_NOACTIVATE;
  }

  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static LRESULT CALLBACK promptProc(HWND hwnd, UINT msg, WPARAM wParam,
                                   LPARAM lParam)
{
  Impl* im = (Impl*)GetWindowLongPtr(hwnd, GWLP_USERDATA);

  switch (msg) {
  case WM_NCCREATE:
    SetWindowLongPtr(hwnd, GWLP_USERDATA,
                     (LONG_PTR)((CREATESTRUCT*)lParam)->lpCreateParams);
    break;

  case WM_PROMPT_UPDATE:
    {
      int minutes;
      std::vector<Prompt> prompts;
      std::vector<Session> sessions;
      {
        const std::lock_guard<std::mutex> a(im->lock);
        minutes = im->pendingMinutes;
        prompts = im->pending;
        sessions = im->pendingSessions;
      }
      apply(im, minutes, prompts, sessions);
      return 0;
    }

  case WM_PROMPT_ANNOUNCE:
    {
      // Give the prompt a moment to arrive: it says it all by itself
      {
        const std::lock_guard<std::mutex> a(im->lock);
        im->sessions = im->pendingSessions;
      }
      SetTimer(hwnd, TIMER_DECIDE, 300, nullptr);
      return 0;
    }

  case WM_ERASEBKGND:
    return 1;

  case WM_PAINT:
    {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      paintMain(im, dc);
      EndPaint(hwnd, &ps);
      return 0;
    }

  case WM_DRAWITEM:
    drawButton(im, (DRAWITEMSTRUCT*)lParam);
    return TRUE;

  case WM_COMMAND:
    if (LOWORD(wParam) == IdRefuseAll) {
      for (Row& r : im->rows) {
        if (!r.answered) {
          r.answered = true;
          im->handler->answerPrompt(r.prompt.id, false, 0);
          EnableWindow(r.approve, FALSE);
          EnableWindow(r.refuse, FALSE);
        }
      }
      return 0;
    }
    if (LOWORD(wParam) == IdDisconnect) {
      RECT rc;
      GetWindowRect(im->disconnect, &rc);
      disconnectFrom(im, {rc.left, rc.bottom});
      return 0;
    }
    break;

  case WM_LBUTTONUP:
    {
      POINT pt = {(short)LOWORD(lParam), (short)HIWORD(lParam)};
      if (im->rows.empty() && im->announcing && PtInRect(&im->closeRect, pt))
        endNotice(im);
      return 0;
    }

  case WM_TIMER:
    if (wParam == TIMER_TICK) {
      // Not while the user is looking at it with the mouse
      RECT rc;
      POINT pt;
      GetWindowRect(hwnd, &rc);
      GetCursorPos(&pt);
      if (PtInRect(&rc, pt))
        im->announceStart += 50;
      if (GetTickCount64() - im->announceStart >=
          (ULONGLONG)im->announceTotal) {
        endNotice(im);
        return 0;
      }
      InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    }
    if (wParam == TIMER_BUSY) {
      tellBusy(im);
      return 0;
    }
    if (wParam == TIMER_DECIDE) {
      KillTimer(hwnd, TIMER_DECIDE);
      int seconds;
      {
        const std::lock_guard<std::mutex> a(im->lock);
        seconds = im->announceWantedSeconds;
      }
      startNotice(im, seconds);
      return 0;
    }
    break;

  case WM_MOUSEACTIVATE:
    // Clicks work, but the window doesn't take the keyboard
    return MA_NOACTIVATE;

  case WM_CLOSE:
    // No closing it unanswered: the timer or an answer ends it
    return 0;

  case WM_SETTINGCHANGE:
    // The light or dark setting may have changed
    if (lParam && (wcscmp((const wchar_t*)lParam, L"ImmersiveColorSet") == 0)) {
      makeResources(im);
      relayout(im);
    }
    break;

  case WM_DPICHANGED:
  case WM_DISPLAYCHANGE:
    {
      if (msg == WM_DPICHANGED)
        im->dpi = HIWORD(wParam);
      makeResources(im);
      for (Row& r : im->rows) {
        for (HWND w : {r.period, r.hours, r.minutes, r.approve, r.refuse})
          if (w)
            SendMessage(w, WM_SETFONT, (WPARAM)im->font, TRUE);
      }
      for (HWND w : {im->disconnect, im->refuseAll})
        if (w)
          SendMessage(w, WM_SETFONT, (WPARAM)im->font, TRUE);
      relayout(im);
      return 0;
    }
  }

  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

PromptWindow::PromptWindow(Handler* handler, bool onInputDesktop)
  : impl(new Impl)
{
  impl->handler = handler;
  // On the lock screen the SYSTEM server only asks; the agent says the rest
  if (onInputDesktop)
    impl->announceSeconds = 0;
  thread = std::thread(&PromptWindow::threadMain, this, onInputDesktop);
  std::unique_lock<std::mutex> l(impl->lock);
  impl->ready.wait(l, [this]() { return impl->started; });
}

PromptWindow::~PromptWindow()
{
  {
    const std::lock_guard<std::mutex> a(impl->lock);
    if (impl->hwnd)
      PostMessage(impl->hwnd, WM_QUIT, 0, 0);
  }
  thread.join();
  delete impl;
}

bool PromptWindow::responsive()
{
  HWND hwnd;
  {
    const std::lock_guard<std::mutex> a(impl->lock);
    hwnd = impl->hwnd;
  }
  return windowAnswers(hwnd);
}

void PromptWindow::update(int defaultMinutes,
                          const std::vector<access::Prompt>& prompts)
{
  const std::lock_guard<std::mutex> a(impl->lock);
  impl->pendingMinutes = defaultMinutes;
  impl->pending = prompts;
  if (impl->hwnd)
    PostMessage(impl->hwnd, WM_PROMPT_UPDATE, 0, 0);
}

void PromptWindow::setSessions(const std::vector<Session>& sessions)
{
  const std::lock_guard<std::mutex> a(impl->lock);
  impl->pendingSessions = sessions;
  if (impl->hwnd)
    PostMessage(impl->hwnd, WM_PROMPT_UPDATE, 0, 0);
}

void PromptWindow::announce(const std::vector<Session>& sessions, int seconds)
{
  const std::lock_guard<std::mutex> a(impl->lock);
  impl->pendingSessions = sessions;
  impl->announceWantedSeconds = seconds;
  if (impl->hwnd)
    PostMessage(impl->hwnd, WM_PROMPT_ANNOUNCE, 0, 0);
}

void PromptWindow::setAnnounceSeconds(int seconds)
{
  const std::lock_guard<std::mutex> a(impl->lock);
  impl->announceSeconds = seconds;
}

void PromptWindow::threadMain(bool onInputDesktop)
{
  Impl* im = impl;
  HWND hwnd = nullptr;

  // The lock screen's desktop, for the SYSTEM server; this thread has no
  // windows yet, so it may still change desktops
  if (!onInputDesktop || rfb::win32::changeDesktop()) {
    INITCOMMONCONTROLSEX icc = {sizeof(icc), ICC_UPDOWN_CLASS};
    InitCommonControlsEx(&icc);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = promptProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"HeraldVNCPrompt";
    RegisterClassExW(&wc);
    WNDCLASSEXW hc = wc;
    hc.lpfnWndProc = hostProc;
    hc.lpszClassName = L"HeraldVNCPromptList";
    RegisterClassExW(&hc);

    POINT origin = {0, 0};
    im->dpi = monitorDpi(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY));
    makeResources(im);
    hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE |
                           WS_EX_TOOLWINDOW, L"HeraldVNCPrompt",
                           L"HeraldVNC", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 10, 10, nullptr,
                           nullptr, GetModuleHandle(nullptr), im);
    if (hwnd) {
      im->hwnd = hwnd;
      roundCorners(hwnd);
      im->host = CreateWindowExW(0, L"HeraldVNCPromptList", L"",
                                 WS_CHILD | WS_VSCROLL | WS_CLIPCHILDREN, 0,
                                 0, 10, 10, hwnd, nullptr,
                                 GetModuleHandle(nullptr), im);
      im->disconnect = CreateWindowW(L"BUTTON", L"Disconnect", WS_CHILD |
                                     BS_OWNERDRAW, 0, 0, 10, 10, hwnd,
                                     (HMENU)(INT_PTR)IdDisconnect,
                                     GetModuleHandle(nullptr), nullptr);
      SendMessage(im->disconnect, WM_SETFONT, (WPARAM)im->font, TRUE);
    }
    if (!hwnd || !im->host || !im->disconnect)
      vlog.error("Unable to create the prompt window: %lu", GetLastError());
  } else {
    vlog.error("Unable to switch to the input desktop for the prompt");
  }

  {
    const std::lock_guard<std::mutex> a(im->lock);
    im->hwnd = hwnd;
    im->started = true;
    if (hwnd && !im->pending.empty())
      PostMessage(hwnd, WM_PROMPT_UPDATE, 0, 0);
  }
  im->ready.notify_all();
  if (!hwnd)
    return;

  MSG msg;
  while (GetMessage(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessage(&msg);
  }

  for (Row& r : im->rows)
    destroyRow(r);
  DestroyWindow(hwnd);
  if (im->font)
    DeleteObject(im->font);
  if (im->bold)
    DeleteObject(im->bold);
  if (im->smallFont)
    DeleteObject(im->smallFont);
  if (im->bgBrush)
    DeleteObject(im->bgBrush);
  if (im->cardBrush)
    DeleteObject(im->cardBrush);
  const std::lock_guard<std::mutex> a(im->lock);
  im->hwnd = nullptr;
}
