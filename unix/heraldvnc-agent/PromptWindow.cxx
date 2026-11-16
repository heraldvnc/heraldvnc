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
#include <stdio.h>

#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#if QT_VERSION >= 0x050000
#include <QScreen>
#else
#include <QDesktopWidget>
#endif

#include "PromptWindow.h"

using namespace herald;

// The approval periods, in minutes; 0 is "Custom..."
static const int Periods[] = {15, 30, 45, 60, 120, 180, 240, 0};
static const char* PeriodNames[] = {
  "15 minutes", "30 minutes", "45 minutes", "1 hour", "2 hours",
  "3 hours", "4 hours", "Custom…"
};
static const int PeriodCount = sizeof(Periods) / sizeof(Periods[0]);

static QString clockText(int seconds)
{
  return QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10,
                                                  QChar('0'));
}

// -=- PromptRow

PromptRow::PromptRow(quint64 id, QWidget* parent)
  : QFrame(parent), id_(id), total(0), periodSet(false)
{
  setObjectName("card");

  title = new QLabel(this);
  title->setObjectName("title");
  address = new QLabel(this);
  address->setObjectName("muted");
  detail = new QLabel(this);
  detail->setObjectName("muted");
  detail->setWordWrap(true);

  bar = new QProgressBar(this);
  bar->setTextVisible(false);
  bar->setFixedHeight(4);
  bar->setRange(0, 1000);

  // How long an approval lasts (Require Authorization only)
  periodBox = new QWidget(this);
  QHBoxLayout* pl = new QHBoxLayout(periodBox);
  pl->setContentsMargins(0, 0, 0, 0);
  QLabel* pLabel = new QLabel(tr("Approval lasts"), periodBox);
  pLabel->setObjectName("muted");
  period = new QComboBox(periodBox);
  period->setFocusPolicy(Qt::NoFocus);
  for (int i = 0; i < PeriodCount; i++)
    period->addItem(tr(PeriodNames[i]));
  pl->addWidget(pLabel);
  pl->addWidget(period, 1);

  customBox = new QWidget(this);
  QHBoxLayout* cl = new QHBoxLayout(customBox);
  cl->setContentsMargins(0, 0, 0, 0);
  hours = new QSpinBox(customBox);
  hours->setRange(0, 24);
  hours->setSuffix(tr(" h"));
  hours->setFocusPolicy(Qt::NoFocus);
  mins = new QSpinBox(customBox);
  mins->setRange(0, 55);
  mins->setSingleStep(5);
  mins->setSuffix(tr(" min"));
  mins->setFocusPolicy(Qt::NoFocus);
  cl->addStretch(1);
  cl->addWidget(hours);
  cl->addWidget(mins);
  customBox->hide();

  approveButton = new QPushButton(tr("Approve"), this);
  approveButton->setObjectName("approve");
  approveButton->setFocusPolicy(Qt::NoFocus);
  approveButton->setCursor(Qt::PointingHandCursor);
  refuseButton = new QPushButton(tr("Refuse"), this);
  refuseButton->setObjectName("refuse");
  refuseButton->setFocusPolicy(Qt::NoFocus);
  refuseButton->setCursor(Qt::PointingHandCursor);

  QHBoxLayout* buttons = new QHBoxLayout();
  buttons->setSpacing(8);
  buttons->addStretch(1);
  buttons->addWidget(refuseButton);
  buttons->addWidget(approveButton);

  QVBoxLayout* l = new QVBoxLayout(this);
  l->setContentsMargins(16, 14, 16, 14);
  l->setSpacing(6);
  l->addWidget(title);
  l->addWidget(address);
  l->addSpacing(2);
  l->addWidget(detail);
  l->addWidget(bar);
  l->addSpacing(4);
  l->addWidget(periodBox);
  l->addWidget(customBox);
  l->addSpacing(4);
  l->addLayout(buttons);

  connect(approveButton, SIGNAL(clicked()), this, SLOT(approveClicked()));
  connect(refuseButton, SIGNAL(clicked()), this, SLOT(refuseClicked()));
  connect(period, SIGNAL(currentIndexChanged(int)),
          this, SLOT(periodChanged(int)));
}

void PromptRow::periodChanged(int index)
{
  customBox->setVisible(index >= 0 && Periods[index] == 0);
  window()->adjustSize();
}

int PromptRow::minutes() const
{
  int index = period->currentIndex();
  int m = (index >= 0 && index < PeriodCount) ? Periods[index] : 60;
  if (m == 0)
    m = hours->value() * 60 + mins->value();
  // At least a minute, and no more than a day
  return m < 1 ? 1 : (m > 1440 ? 1440 : m);
}

void PromptRow::approveClicked()
{
  emit approve(id_, minutes());
}

void PromptRow::refuseClicked()
{
  emit refuse(id_);
}

void PromptRow::update(int defaultMinutes, const access::Prompt& p)
{
  QString name = p.who.user.empty() ? tr("Unknown Remote User") :
                                      QString::fromUtf8(p.who.user.c_str());
  if (p.who.unverified && !p.who.user.empty())
    name += tr(" (unverified)");
  title->setText(name);
  address->setText(QString::fromUtf8(p.who.address.c_str()));

  QString text;
  if (p.expiring)
    text = tr("Approval ends in %1. Approve to renew it.")
             .arg(clockText(p.secondsLeft));
  else if (p.require)
    text = tr("Asks to view and control this computer. Waiting for your "
              "answer: %1 s").arg(p.secondsLeft);
  else
    text = tr("Can see the screen now, and gets control in %1 s unless you "
              "refuse.").arg(p.secondsLeft);
  if (p.connections > 1)
    text += tr(" (%1 connections)").arg(p.connections);
  if (p.paused)
    text += tr(" Paused while the screen is locked.");
  detail->setText(text);

  // How much time is left, of what it started with
  if (p.secondsLeft > total)
    total = p.secondsLeft;
  bar->setValue(total ? (int)(1000LL * p.secondsLeft / total) : 0);

  periodBox->setVisible(p.require);
  if (p.require && !periodSet) {
    // The default period, or "Custom" holding it
    int pick = PeriodCount - 1;
    for (int i = 0; i < PeriodCount - 1; i++)
      if (Periods[i] == defaultMinutes)
        pick = i;
    if (pick == PeriodCount - 1) {
      hours->setValue(defaultMinutes / 60);
      mins->setValue((defaultMinutes % 60) / 5 * 5);
    }
    period->setCurrentIndex(pick);
    periodSet = true;
  }
}

// -=- PromptWindow

PromptWindow::PromptWindow()
  : QWidget(nullptr)
{
  setWindowTitle(tr("HeraldVNC"));
  Qt::WindowFlags f = Qt::Tool | Qt::WindowStaysOnTopHint |
                      Qt::CustomizeWindowHint | Qt::WindowTitleHint;
#if QT_VERSION >= 0x050000
  f |= Qt::WindowDoesNotAcceptFocus;
#endif
  setWindowFlags(f);
#if QT_VERSION < 0x050000
  setAttribute(Qt::WA_X11DoNotAcceptFocus);
#endif
  setAttribute(Qt::WA_ShowWithoutActivating);
  setFocusPolicy(Qt::NoFocus);

  QVBoxLayout* outer = new QVBoxLayout(this);
  outer->setContentsMargins(14, 14, 14, 14);
  outer->setSpacing(10);

  QLabel* heading = new QLabel(tr("Remote access request"), this);
  heading->setObjectName("heading");
  outer->addWidget(heading);

  rows = new QVBoxLayout();
  rows->setSpacing(10);
  outer->addLayout(rows);

  refuseAllButton = new QPushButton(tr("Refuse all"), this);
  refuseAllButton->setObjectName("refuse");
  refuseAllButton->setFocusPolicy(Qt::NoFocus);
  refuseAllButton->setCursor(Qt::PointingHandCursor);
  outer->addWidget(refuseAllButton, 0, Qt::AlignRight);
  refuseAllButton->hide();
  connect(refuseAllButton, SIGNAL(clicked()), this, SLOT(refuseAll()));

  setFixedWidth(380);
  styling = false;
  applyStyle();
}

void PromptWindow::changeEvent(QEvent* e)
{
  QWidget::changeEvent(e);
  // The desktop changed its colors
  if (e->type() == QEvent::PaletteChange ||
      e->type() == QEvent::ApplicationPaletteChange)
    applyStyle();
}

// Flat, rounded and quiet, in whatever colors the desktop is using
void PromptWindow::applyStyle()
{
  QPalette pal = QApplication::palette();
  QColor window = pal.color(QPalette::Window);
  bool dark = window.lightness() < 128;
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

  QString css = QString(
    "PromptWindow { background: %1; }"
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
    "QComboBox, QSpinBox { border: 1px solid %5; border-radius: 6px; "
    "  padding: 3px 8px; background: transparent; color: %2; }")
    .arg(window.name(), text.name(), muted.name(), card.name(),
         border.name())
    .arg(accent.name(), hover.name(), onAccent.name(), accentHover.name());
  // Setting it raises palette events: only a real change goes on
  if (css == lastStyle || styling)
    return;
  styling = true;
  lastStyle = css;
  setStyleSheet(css);
  styling = false;
}

void PromptWindow::rowApproved(quint64 id, int minutes)
{
  emit answered(id, true, minutes);
}

void PromptWindow::rowRefused(quint64 id)
{
  emit answered(id, false, 0);
}

void PromptWindow::refuseAll()
{
  // Each of those on the screen now
  std::vector<quint64> ids = shown;
  for (size_t i = 0; i < ids.size(); i++)
    emit answered(ids[i], false, 0);
}

void PromptWindow::place()
{
  // Bottom right, above the panel, where a notification would be
#if QT_VERSION >= 0x050000
  QScreen* screen = QGuiApplication::primaryScreen();
  QRect area = screen ? screen->availableGeometry() : QRect(0, 0, 1024, 768);
#else
  QRect area = QApplication::desktop()->availableGeometry(
                 QApplication::desktop()->primaryScreen());
#endif
  adjustSize();
  move(area.right() - width() - 16, area.bottom() - height() - 16);
}

void PromptWindow::update(int defaultMinutes,
                          const std::vector<access::Prompt>& prompts)
{
  bool structural = prompts.size() != shown.size();
  for (size_t i = 0; !structural && i < prompts.size(); i++)
    structural = prompts[i].id != shown[i];

  if (structural) {
    // Rows for who is new; the others stay as they are (a half-chosen
    // period survives, and so does a hover)
    QMap<quint64, PromptRow*> keep;
    for (size_t i = 0; i < prompts.size(); i++) {
      PromptRow* row = byId.take(prompts[i].id);
      if (!row) {
        row = new PromptRow(prompts[i].id, this);
        connect(row, SIGNAL(approve(quint64, int)),
                this, SLOT(rowApproved(quint64, int)));
        connect(row, SIGNAL(refuse(quint64)),
                this, SLOT(rowRefused(quint64)));
      }
      keep.insert(prompts[i].id, row);
    }
    // Those that were answered or timed out
    QMap<quint64, PromptRow*>::iterator it;
    for (it = byId.begin(); it != byId.end(); ++it) {
      rows->removeWidget(it.value());
      it.value()->deleteLater();
    }
    byId = keep;
    shown.clear();
    for (size_t i = 0; i < prompts.size(); i++) {
      rows->removeWidget(byId[prompts[i].id]);
      rows->addWidget(byId[prompts[i].id]);
      byId[prompts[i].id]->show();
      shown.push_back(prompts[i].id);
    }
    refuseAllButton->setVisible(prompts.size() > 1);
  }

  for (size_t i = 0; i < prompts.size(); i++)
    byId[prompts[i].id]->update(defaultMinutes, prompts[i]);

  if (prompts.empty()) {
    hide();
    return;
  }
  if (structural || !isVisible()) {
    // Sized after the layout has the new rows
    QTimer::singleShot(0, this, SLOT(place()));
    if (!isVisible()) {
      show();
      raise();
    }
  }
}
