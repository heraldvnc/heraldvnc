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

// -=- PromptWindow.cxx

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <winvnc/PromptWindow.h>
#include <winvnc/UiHelpers.h>

#include <condition_variable>

#include <core/LogWriter.h>

#include <rfb_win32/Service.h>

using namespace core;
using namespace winvnc;
using namespace winvnc::access;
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

// Sizes in DIPs
static const int Width = 500;
static const int Pad = 16;
static const int TitleHeight = 26;
static const int RowHeight = 94;
static const int ControlHeight = 28;
static const int FooterHeight = 44;

// Child control ids: per row, Base + row * Stride + one of these
static const int IdBase = 2000;
static const int IdStride = 10;
enum { IdPeriod, IdApprove, IdRefuse, IdHours, IdMinutes };
static const int IdRefuseAll = 1999;

static const int periods[] = {15, 30, 45, 60, 120, 180, 240};
static const wchar_t* periodNames[] = {
  L"15 minutes", L"30 minutes", L"45 minutes", L"1 hour", L"2 hours",
  L"3 hours", L"4 hours", L"Custom\x2026"
};
static const int CustomIndex = 7;

struct Row {
  Prompt prompt;
  HWND period, hours, minutes, approve, refuse;
  bool answered;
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

  // The prompt's thread only
  int defaultMinutes = 60;
  std::vector<Row> rows;
  HWND refuseAll = nullptr;
  UINT dpi = 96;
  HFONT font = nullptr;
};

typedef PromptWindow::Impl Impl;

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
  if (p.paused)
    s += L" Paused while a Windows prompt is showing.";
  return s;
}

static int rowTop(const Impl* im, size_t i)
{
  return scale(Pad + TitleHeight, im->dpi) + (int)i * scale(RowHeight,
                                                             im->dpi);
}

static void destroyRow(Row& r)
{
  for (HWND w : {r.period, r.hours, r.minutes, r.approve, r.refuse}) {
    if (w)
      DestroyWindow(w);
  }
}

static HWND child(Impl* im, const wchar_t* cls, const wchar_t* text,
                  DWORD style, int id)
{
  HWND w = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                           0, 0, 10, 10, im->hwnd, (HMENU)(INT_PTR)id,
                           GetModuleHandle(nullptr), nullptr);
  SendMessage(w, WM_SETFONT, (WPARAM)im->font, TRUE);
  return w;
}

static void makeRow(Impl* im, Row& r, int index)
{
  int base = IdBase + index * IdStride;

  r.period = r.hours = r.minutes = nullptr;
  if (r.prompt.require) {
    r.period = child(im, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP |
                     WS_VSCROLL, base + IdPeriod);
    int select = 3;
    for (int i = 0; i <= CustomIndex; i++) {
      SendMessageW(r.period, CB_ADDSTRING, 0, (LPARAM)periodNames[i]);
      if ((i < CustomIndex) && (periods[i] == im->defaultMinutes))
        select = i;
    }
    SendMessage(r.period, CB_SETCURSEL, select, 0);
    r.hours = child(im, L"EDIT", L"1", ES_NUMBER | WS_BORDER,
                    base + IdHours);
    r.minutes = child(im, L"EDIT", L"0", ES_NUMBER | WS_BORDER,
                      base + IdMinutes);
    SendMessage(r.hours, EM_LIMITTEXT, 2, 0);
    SendMessage(r.minutes, EM_LIMITTEXT, 2, 0);
  }
  r.approve = child(im, L"BUTTON", L"Approve", BS_PUSHBUTTON,
                    base + IdApprove);
  r.refuse = child(im, L"BUTTON", L"Refuse", BS_PUSHBUTTON,
                   base + IdRefuse);
  r.answered = false;
}

static void placeRows(Impl* im)
{
  int width = scale(Width, im->dpi), pad = scale(Pad, im->dpi);
  int ch = scale(ControlHeight, im->dpi), bw = scale(90, im->dpi);
  int gap = scale(8, im->dpi);

  for (size_t i = 0; i < im->rows.size(); i++) {
    Row& r = im->rows[i];
    int y = rowTop(im, i) + scale(50, im->dpi);
    MoveWindow(r.refuse, width - pad - bw, y, bw, ch, TRUE);
    MoveWindow(r.approve, width - pad - 2 * bw - gap, y, bw, ch, TRUE);
    if (r.period) {
      MoveWindow(r.period, pad, y, scale(130, im->dpi), scale(220, im->dpi),
                 TRUE);
      bool custom = SendMessage(r.period, CB_GETCURSEL, 0, 0) == CustomIndex;
      int ew = scale(34, im->dpi);
      MoveWindow(r.hours, pad + scale(138, im->dpi), y + scale(2, im->dpi),
                 ew, ch - scale(4, im->dpi), TRUE);
      MoveWindow(r.minutes, pad + scale(138 + 34 + 22, im->dpi),
                 y + scale(2, im->dpi), ew, ch - scale(4, im->dpi), TRUE);
      ShowWindow(r.hours, custom ? SW_SHOWNA : SW_HIDE);
      ShowWindow(r.minutes, custom ? SW_SHOWNA : SW_HIDE);
    }
    EnableWindow(r.approve, !r.answered);
    EnableWindow(r.refuse, !r.answered);
  }

  if (im->refuseAll) {
    int y = rowTop(im, im->rows.size()) + scale(8, im->dpi);
    MoveWindow(im->refuseAll, width - pad - scale(110, im->dpi), y,
               scale(110, im->dpi), ch, TRUE);
  }
}

static int chosenMinutes(const Row& r)
{
  if (!r.period)
    return 0;
  int i = SendMessage(r.period, CB_GETCURSEL, 0, 0);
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

static void apply(Impl* im, int defaultMinutes,
                  const std::vector<Prompt>& prompts)
{
  im->defaultMinutes = defaultMinutes;

  if (prompts.empty()) {
    for (Row& r : im->rows)
      destroyRow(r);
    im->rows.clear();
    if (im->refuseAll) {
      DestroyWindow(im->refuseAll);
      im->refuseAll = nullptr;
    }
    ShowWindow(im->hwnd, SW_HIDE);
    return;
  }

  // Keep the rows (and what the user picked) of prompts still there
  std::vector<Row> rows;
  bool someoneNew = false;
  for (const Prompt& p : prompts) {
    bool found = false;
    for (Row& r : im->rows) {
      if (r.prompt.id == p.id) {
        r.prompt = p;
        rows.push_back(r);
        r.period = r.hours = r.minutes = r.approve = r.refuse = nullptr;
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
    int base = IdBase + i * IdStride;
    if (!r.approve) {
      makeRow(im, r, i);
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

  if ((im->rows.size() > 1) && !im->refuseAll)
    im->refuseAll = child(im, L"BUTTON", L"Refuse all", BS_PUSHBUTTON,
                          IdRefuseAll);
  else if ((im->rows.size() <= 1) && im->refuseAll) {
    DestroyWindow(im->refuseAll);
    im->refuseAll = nullptr;
  }

  // Centred on the primary monitor, on top, without taking the focus
  RECT work;
  SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
  int w = scale(Width, im->dpi);
  int h = rowTop(im, im->rows.size()) +
          (im->refuseAll ? scale(FooterHeight, im->dpi) : 0) +
          scale(Pad / 2, im->dpi);
  RECT rc = {0, 0, w, h};
  AdjustWindowRectEx(&rc, GetWindowLong(im->hwnd, GWL_STYLE), FALSE,
                     GetWindowLong(im->hwnd, GWL_EXSTYLE));
  int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
  SetWindowPos(im->hwnd, HWND_TOPMOST,
               work.left + (work.right - work.left - ww) / 2,
               work.top + (work.bottom - work.top - wh) / 2, ww, wh,
               SWP_NOACTIVATE | SWP_SHOWWINDOW);
  placeRows(im);
  InvalidateRect(im->hwnd, nullptr, TRUE);

  if (someoneNew)
    wakeDisplay();
}

static void paint(Impl* im, HDC dc)
{
  RECT rc;
  GetClientRect(im->hwnd, &rc);
  FillRect(dc, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));

  int pad = scale(Pad, im->dpi);
  SetBkMode(dc, TRANSPARENT);

  HFONT bold = makeFont(im->dpi, 11, true);
  HGDIOBJ old = SelectObject(dc, bold);
  drawDot(dc, pad + scale(5, im->dpi), pad + scale(TitleHeight / 2 - 4,
                                                   im->dpi),
          scale(5, im->dpi));
  SetTextColor(dc, Ink);
  TextOutW(dc, pad + scale(16, im->dpi), pad - scale(4, im->dpi),
           L"Remote access request", 21);
  SelectObject(dc, old);
  DeleteObject(bold);

  HFONT nameFont = makeFont(im->dpi, 10, true);
  HBRUSH line = CreateSolidBrush(Border);
  for (size_t i = 0; i < im->rows.size(); i++) {
    const Prompt& p = im->rows[i].prompt;
    int y = rowTop(im, i);
    RECT sep = {pad, y - scale(6, im->dpi), rc.right - pad,
                y - scale(5, im->dpi)};
    FillRect(dc, &sep, line);

    std::vector<TextRun> runs = {
      {p.who.user.empty() ? "Unknown Remote User" : p.who.user,
       p.who.user.empty()},
      {" at " + p.who.address, false}
    };
    std::vector<Piece> pieces;
    int used;
    old = SelectObject(dc, nameFont);
    layout(dc, runs, rc.right - 2 * pad, false, 0, &pieces, &used);
    drawPieces(dc, pieces, pad, y, Ink, Red);
    SelectObject(dc, old);

    old = SelectObject(dc, im->font);
    SetTextColor(dc, RGB(0x40, 0x40, 0x40));
    RECT text = {pad, y + scale(22, im->dpi), rc.right - pad,
                 y + scale(48, im->dpi)};
    std::wstring status = statusText(p);
    DrawTextW(dc, status.c_str(), -1, &text, DT_LEFT | DT_WORDBREAK);
    if (im->rows[i].period &&
        (SendMessage(im->rows[i].period, CB_GETCURSEL, 0, 0) ==
         CustomIndex)) {
      SetTextColor(dc, Ink);
      int y2 = y + scale(56, im->dpi);
      TextOutW(dc, pad + scale(138 + 34 + 4, im->dpi), y2, L"h", 1);
      TextOutW(dc, pad + scale(138 + 34 + 22 + 34 + 4, im->dpi), y2, L"m",
               1);
    }
    SelectObject(dc, old);
  }
  DeleteObject(line);
  DeleteObject(nameFont);
}

static LRESULT CALLBACK promptProc(HWND hwnd, UINT msg, WPARAM wParam,
                                   LPARAM lParam)
{
  PromptWindow::Impl* im =
    (PromptWindow::Impl*)GetWindowLongPtr(hwnd, GWLP_USERDATA);

  switch (msg) {
  case WM_NCCREATE:
    SetWindowLongPtr(hwnd, GWLP_USERDATA,
                     (LONG_PTR)((CREATESTRUCT*)lParam)->lpCreateParams);
    break;

  case WM_PROMPT_UPDATE:
    {
      int minutes;
      std::vector<Prompt> prompts;
      {
        const std::lock_guard<std::mutex> a(im->lock);
        minutes = im->pendingMinutes;
        prompts = im->pending;
      }
      apply(im, minutes, prompts);
      return 0;
    }

  case WM_PAINT:
    {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(hwnd, &ps);
      paint(im, dc);
      EndPaint(hwnd, &ps);
      return 0;
    }

  case WM_COMMAND:
    {
      int id = LOWORD(wParam);
      if (id == IdRefuseAll) {
        for (Row& r : im->rows) {
          if (!r.answered) {
            r.answered = true;
            im->handler->answerPrompt(r.prompt.id, false, 0);
          }
        }
        placeRows(im);
        return 0;
      }
      if (id < IdBase)
        break;
      size_t row = (id - IdBase) / IdStride;
      int what = (id - IdBase) % IdStride;
      if (row >= im->rows.size())
        break;
      Row& r = im->rows[row];
      if ((what == IdPeriod) && (HIWORD(wParam) == CBN_SELCHANGE)) {
        placeRows(im);
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
      }
      if (((what == IdApprove) || (what == IdRefuse)) && !r.answered) {
        r.answered = true;
        im->handler->answerPrompt(r.prompt.id, what == IdApprove,
                                  what == IdApprove ? chosenMinutes(r) : 0);
        placeRows(im);
        return 0;
      }
      break;
    }

  case WM_MOUSEACTIVATE:
    // Clicks work, but the window doesn't take the keyboard
    return MA_NOACTIVATE;

  case WM_CLOSE:
    // No closing it unanswered: the timer or an answer ends it
    return 0;

  case WM_DPICHANGED:
    {
      im->dpi = HIWORD(wParam);
      if (im->font)
        DeleteObject(im->font);
      im->font = makeFont(im->dpi, 9, false);
      // Start the rows over at the new size
      std::vector<Prompt> prompts;
      for (const Row& r : im->rows)
        prompts.push_back(r.prompt);
      apply(im, im->defaultMinutes, {});
      apply(im, im->defaultMinutes, prompts);
      return 0;
    }
  }

  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

PromptWindow::PromptWindow(Handler* handler, bool onInputDesktop)
  : impl(new Impl)
{
  impl->handler = handler;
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

void PromptWindow::threadMain(bool onInputDesktop)
{
  Impl* im = impl;
  HWND hwnd = nullptr;

  // The lock screen's desktop, for the SYSTEM server; this thread has no
  // windows yet, so it may still change desktops
  if (!onInputDesktop || rfb::win32::changeDesktop()) {
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = promptProc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
    wc.lpszClassName = L"HeraldVNCPrompt";
    RegisterClassExW(&wc);

    POINT origin = {0, 0};
    im->dpi = monitorDpi(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY));
    im->font = makeFont(im->dpi, 9, false);
    hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE |
                           WS_EX_TOOLWINDOW, L"HeraldVNCPrompt",
                           L"HeraldVNC", WS_POPUP | WS_CAPTION, 0, 0, 10, 10,
                           nullptr, nullptr, GetModuleHandle(nullptr), im);
    if (!hwnd)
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
  const std::lock_guard<std::mutex> a(im->lock);
  im->hwnd = nullptr;
}
