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
#include <QApplication>
#include <QColor>
#include <QPalette>

#if QT_VERSION >= 0x050000
#include <QGuiApplication>
#include <QScreen>
#else
#include <QDesktopWidget>
#endif

#include "Style.h"

bool darkPalette()
{
  return QApplication::palette().color(QPalette::Window).lightness() < 128;
}

QString cardStyleSheet()
{
  QPalette pal = QApplication::palette();
  QColor window = pal.color(QPalette::Window);
  bool dark = darkPalette();
  QColor text = pal.color(QPalette::WindowText);
  QColor card = dark ? window.lighter(125) : pal.color(QPalette::Base);
  QColor border = dark ? window.lighter(160) : window.darker(112);
  // Quieter text: the text color a third of the way to the background
  QColor muted((text.red() * 2 + window.red()) / 3,
               (text.green() * 2 + window.green()) / 3,
               (text.blue() * 2 + window.blue()) / 3);
  QColor accent = pal.color(QPalette::Highlight);
  QColor onAccent = pal.color(QPalette::HighlightedText);
  QColor accentHover = dark ? accent.lighter(112) : accent.darker(110);
  QColor hover = dark ? window.lighter(140) : window.darker(105);

  return QString(
    "PromptWindow, ToastWindow { background: %1; }"
    "QLabel { color: %2; }"
    "QLabel#heading { font-size: 15px; font-weight: bold; padding: 2px 2px; }"
    "QLabel#title { font-size: 14px; font-weight: bold; }"
    "QLabel#muted { color: %3; }"
    "QFrame#card { background: %4; border: 1px solid %5; "
    "  border-radius: 10px; }"
    "QProgressBar { background: %5; border: none; border-radius: 2px; }"
    "QProgressBar::chunk { background: %6; border-radius: 2px; }"
    "QPushButton { border-radius: 6px; padding: 6px 16px; "
    "  border: 1px solid %5; background: transparent; color: %2; }"
    "QPushButton:hover { background: %7; }"
    "QPushButton#approve { background: %6; border: 1px solid %6; "
    "  color: %8; font-weight: bold; }"
    "QPushButton#approve:hover { background: %9; border-color: %9; }"
    "QToolButton#close { border: none; border-radius: 6px; padding: 2px 6px; "
    "  background: transparent; color: %3; }"
    "QToolButton#close:hover { background: %7; }"
    "QScrollArea#scroll, QWidget#rowsHost { background: transparent; "
    "  border: none; }"
    "QScrollBar:vertical { background: %1; width: 8px; margin: 0; }"
    "QScrollBar::handle:vertical { background: %5; border-radius: 4px; "
    "  min-height: 24px; }"
    "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical "
    "  { height: 0; }"
    "QComboBox, QSpinBox { border: 1px solid %5; border-radius: 6px; "
    "  padding: 3px 8px; background: transparent; color: %2; }")
    .arg(window.name(), text.name(), muted.name(), card.name(),
         border.name())
    .arg(accent.name(), hover.name(), onAccent.name(), accentHover.name());
}

QRect primaryWorkArea()
{
#if QT_VERSION >= 0x050000
  QScreen* screen = QGuiApplication::primaryScreen();
  return screen ? screen->availableGeometry() : QRect(0, 0, 1024, 768);
#else
  QDesktopWidget* d = QApplication::desktop();
  return d->availableGeometry(d->primaryScreen());
#endif
}

std::vector<QRect> screenRects()
{
  std::vector<QRect> rects;
#if QT_VERSION >= 0x050000
  QList<QScreen*> screens = QGuiApplication::screens();
  for (int i = 0; i < screens.size(); i++)
    rects.push_back(screens[i]->geometry());
#else
  QDesktopWidget* d = QApplication::desktop();
  for (int i = 0; i < d->screenCount(); i++)
    rects.push_back(d->screenGeometry(i));
#endif
  return rects;
}

static QString escape(const std::string& s)
{
  QString t = QString::fromUtf8(s.c_str());
  t.replace("&", "&amp;");
  t.replace("<", "&lt;");
  t.replace(">", "&gt;");
  return t;
}

QString richText(const std::vector<herald::TextRun>& runs, bool dark)
{
  QString html;
  for (size_t i = 0; i < runs.size(); i++) {
    if (runs[i].alert)
      html += QString("<b style='color:%1'>%2</b>")
                .arg(dark ? "#ff6b78" : "#c42b1c").arg(escape(runs[i].text));
    else
      html += escape(runs[i].text);
  }
  return html;
}
