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
#include <string.h>

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QTimer>

#if QT_VERSION >= 0x050000
#include <QGuiApplication>
#endif

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include "Banner.h"
#include "Layer.h"
#include "Style.h"

using namespace herald;

// Height and text size for Small, Medium and Large
static const int Heights[] = {14, 16, 18};
static const int TextPixels[] = {10, 11, 12};

static const QColor Navy(0x14, 0x21, 0x3d);
static const QColor RedOnNavy(0xff, 0x6b, 0x78);

static int textWidth(const QFontMetrics& fm, const QString& t)
{
#if QT_VERSION >= 0x050B00
  return fm.horizontalAdvance(t);
#else
  return fm.width(t);
#endif
}

static bool onX11()
{
#if QT_VERSION >= 0x050000
  return QGuiApplication::platformName() == "xcb";
#else
  return true;
#endif
}

BannerBar::BannerBar(const QRect& screen, int size, bool reserve)
  : QWidget(nullptr), screen_(screen), size_(size), reserve_(reserve)
{
  Qt::WindowFlags f = Qt::Window | Qt::FramelessWindowHint |
                      Qt::WindowStaysOnTopHint;
  // Unmanaged: the window manager can't move anything for it, put a
  // fullscreen window over it, or move it
  if (!reserve_)
    f |= Qt::X11BypassWindowManagerHint;
#if QT_VERSION >= 0x050000
  f |= Qt::WindowDoesNotAcceptFocus;
#endif
  setWindowFlags(f);
#if QT_VERSION < 0x050000
  setAttribute(Qt::WA_X11DoNotAcceptFocus);
#endif
  setAttribute(Qt::WA_ShowWithoutActivating);
  setFocusPolicy(Qt::NoFocus);
  setCursor(Qt::PointingHandCursor);
  setWindowTitle("HeraldVNC banner");
  setGeometry(screen.x(), screen.y(), screen.width(), Heights[size_]);
  // A native window now, so its properties can be set before it shows
  winId();
  layer::banner(this, screen_, Heights[size_], reserve_);
  reserveSpace();
}

void BannerBar::setSize(int size)
{
  size_ = size;
  setGeometry(screen_.x(), screen_.y(), screen_.width(), Heights[size_]);
  layer::banner(this, screen_, Heights[size_], reserve_);
  reserveSpace();
  update();
}

void BannerBar::keepOnTop()
{
  if (isVisible())
    raise();
}

void BannerBar::setSessions(const std::vector<Session>& s)
{
  sessions = s;
  update();
}

// A dock window that keeps the space: no maximized window or panel goes
// under it
void BannerBar::reserveSpace()
{
  if (!onX11() || !reserve_)
    return;
  Display* d = XOpenDisplay(nullptr);
  if (!d)
    return;
  Window w = (Window)winId();
  int h = Heights[size_];

  Atom type = XInternAtom(d, "_NET_WM_WINDOW_TYPE", False);
  Atom dock = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DOCK", False);
  XChangeProperty(d, w, type, XA_ATOM, 32, PropModeReplace,
                  (unsigned char*)&dock, 1);

  // Top strut: from the top of the root window to our bottom edge
  long top = screen_.y() + h;
  long partial[12] = {0, 0, top, 0, 0, 0, 0, 0,
                      screen_.x(), screen_.x() + screen_.width() - 1, 0, 0};
  XChangeProperty(d, w, XInternAtom(d, "_NET_WM_STRUT_PARTIAL", False),
                  XA_CARDINAL, 32, PropModeReplace,
                  (unsigned char*)partial, 12);
  long strut[4] = {0, 0, top, 0};
  XChangeProperty(d, w, XInternAtom(d, "_NET_WM_STRUT", False),
                  XA_CARDINAL, 32, PropModeReplace,
                  (unsigned char*)strut, 4);

  // On every desktop, above the rest, not in the task bar
  long desktop = (long)0xFFFFFFFF;
  XChangeProperty(d, w, XInternAtom(d, "_NET_WM_DESKTOP", False),
                  XA_CARDINAL, 32, PropModeReplace,
                  (unsigned char*)&desktop, 1);
  Atom state[4] = {XInternAtom(d, "_NET_WM_STATE_ABOVE", False),
                   XInternAtom(d, "_NET_WM_STATE_STICKY", False),
                   XInternAtom(d, "_NET_WM_STATE_SKIP_TASKBAR", False),
                   XInternAtom(d, "_NET_WM_STATE_SKIP_PAGER", False)};
  XChangeProperty(d, w, XInternAtom(d, "_NET_WM_STATE", False), XA_ATOM, 32,
                  PropModeReplace, (unsigned char*)state, 4);
  XFlush(d);
  XCloseDisplay(d);
}

void BannerBar::paintEvent(QPaintEvent*)
{
  QPainter p(this);
  p.fillRect(rect(), Navy);

  QFont font = p.font();
  font.setPixelSize(TextPixels[size_]);
  p.setFont(font);
  QFontMetrics fm(font);

  // As many names as fit across the screen, then "and N more"
  std::vector<TextRun> runs;
  int total = 0;
  static const size_t caps[] = {0, 4, 3, 2, 1};
  for (unsigned c = 0; c < sizeof(caps) / sizeof(caps[0]); c++) {
    runs = notificationText(sessions, caps[c]);
    total = 0;
    for (size_t i = 0; i < runs.size(); i++)
      total += textWidth(fm, QString::fromUtf8(runs[i].text.c_str()));
    if (total <= width() - 48)
      break;
  }
  total = 0;
  for (size_t i = 0; i < runs.size(); i++)
    total += textWidth(fm, QString::fromUtf8(runs[i].text.c_str()));
  int x = (width() - total) / 2;
  if (x < 24)
    x = 24;
  int y = (height() + fm.ascent() - fm.descent()) / 2;

  // A red dot either side of the text, as a pulse of attention
  p.setRenderHint(QPainter::Antialiasing);
  p.setPen(Qt::NoPen);
  p.setBrush(RedOnNavy);
  p.drawEllipse(QPoint(x - 11, height() / 2), 3, 3);
  p.drawEllipse(QPoint(x + total + 11, height() / 2), 3, 3);

  for (size_t i = 0; i < runs.size(); i++) {
    QString t = QString::fromUtf8(runs[i].text.c_str());
    p.setPen(runs[i].alert ? RedOnNavy : QColor(0xff, 0xff, 0xff));
    p.drawText(x, y, t);
    x += textWidth(fm, t);
  }
}

void BannerBar::mouseReleaseEvent(QMouseEvent* e)
{
#if QT_VERSION >= 0x060000
  emit clicked(e->globalPosition().toPoint());
#else
  emit clicked(e->globalPos());
#endif
}

// -=- Banners

// Which banner it was: on Wayland a menu needs a window to belong to
void Banners::barClicked(const QPoint& globalPos)
{
  emit clicked(globalPos, qobject_cast<QWidget*>(sender()));
}

Banners::Banners()
  : size(1), enabled(true), reserve(false)
{
  watch = new QTimer(this);
  connect(watch, SIGNAL(timeout()), this, SLOT(sync()));
}

void Banners::clear()
{
  for (size_t i = 0; i < bars.size(); i++)
    delete bars[i];
  bars.clear();
}

void Banners::setSize(int s)
{
  size = s < 0 ? 0 : (s > 2 ? 2 : s);
  for (size_t i = 0; i < bars.size(); i++)
    bars[i]->setSize(size);
}

void Banners::setReserveSpace(bool r)
{
  if (r == reserve)
    return;
  reserve = r;
  // The other kind of window
  clear();
  sync();
}

void Banners::setEnabled(bool e)
{
  enabled = e;
  sync();
}

void Banners::setSessions(const std::vector<Session>& s)
{
  sessions = s;
  sync();
}

// One banner per screen while there is something to say; screens that came
// or went are noticed within a second
void Banners::sync()
{
  if (!enabled || sessions.empty()) {
    watch->stop();
    clear();
    return;
  }
  // Twice a second: new screens, and back on top of whatever came over it
  watch->start(500);

  std::vector<QRect> screens = screenRects();
  bool same = screens.size() == bars.size();
  for (size_t i = 0; same && i < bars.size(); i++)
    same = bars[i]->onScreen(screens[i]);
  if (!same) {
    clear();
    for (size_t i = 0; i < screens.size(); i++) {
      BannerBar* bar = new BannerBar(screens[i], size, reserve);
      connect(bar, SIGNAL(clicked(QPoint)), this, SLOT(barClicked(QPoint)));
      bars.push_back(bar);
    }
  }
  for (size_t i = 0; i < bars.size(); i++) {
    bars[i]->setSessions(sessions);
    if (!bars[i]->isVisible())
      bars[i]->show();
    bars[i]->keepOnTop();
  }
}
