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
#include <stdio.h>

#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QScrollArea>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QMenu>
#include <QVBoxLayout>

#include "PromptWindow.h"
#include "Layer.h"
#include "Style.h"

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
  : QFrame(parent), id_(id), total(0), periodSet(false), touchedSet(false)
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
  period = new PeriodCombo(periodBox);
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
  connect(hours, SIGNAL(valueChanged(int)), this, SLOT(touch()));
  connect(mins, SIGNAL(valueChanged(int)), this, SLOT(touch()));
}

void PromptRow::touch()
{
  touched.start();
  touchedSet = true;
  emit busy();
}

// A list that is open, or a custom period set within the last 20 s: the
// countdown waits. Longer than that and the user has gone away.
bool PromptRow::working() const
{
  if (period->isOpen())
    return true;
  return customBox->isVisible() && touchedSet && touched.elapsed() < 20000;
}

void PromptRow::periodChanged(int index)
{
  if (periodSet)
    touch();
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
  if (p.held)
    text += tr(" Paused while you choose.");
  else if (p.paused)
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
  : QWidget(nullptr), announceTotal(1), announceSeconds(5), announcing(false)
{
  setWindowTitle(tr("HeraldVNC"));
  Qt::WindowFlags f = Qt::Tool | Qt::FramelessWindowHint |
                      Qt::WindowStaysOnTopHint;
#if QT_VERSION >= 0x050000
  f |= Qt::WindowDoesNotAcceptFocus;
#endif
  setWindowFlags(f);
#if QT_VERSION < 0x050000
  setAttribute(Qt::WA_X11DoNotAcceptFocus);
#endif
  setAttribute(Qt::WA_ShowWithoutActivating);
  setFocusPolicy(Qt::NoFocus);
  // Wayland: the compositor keeps it in the corner (place() can't)
  layer::corner(this, 16);

  QVBoxLayout* outer = new QVBoxLayout(this);
  outer->setContentsMargins(14, 12, 14, 14);
  outer->setSpacing(10);

  // A red dot, what this is, and a close button for the plain notice
  QLabel* dot = new QLabel(QString::fromUtf8("\u25cf"), this);
  dot->setStyleSheet("color: #e5484d; font-size: 14px;");
  headingText = new QLabel(tr("HeraldVNC"), this);
  headingText->setObjectName("heading");
  closeButton = new QToolButton(this);
  closeButton->setObjectName("close");
  closeButton->setText(QString::fromUtf8("\u2715"));
  closeButton->setFocusPolicy(Qt::NoFocus);
  closeButton->setCursor(Qt::PointingHandCursor);
  QHBoxLayout* head = new QHBoxLayout();
  head->setSpacing(6);
  head->addWidget(dot);
  head->addWidget(headingText);
  head->addStretch(1);
  head->addWidget(closeButton);
  outer->addLayout(head);

  // Who is waiting; it scrolls when there are more than fit on the screen
  rowsHost = new QWidget();
  rowsHost->setObjectName("rowsHost");
  rows = new QVBoxLayout(rowsHost);
  rows->setContentsMargins(0, 0, 0, 0);
  rows->setSpacing(10);
  scroll = new QScrollArea(this);
  scroll->setObjectName("scroll");
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setFocusPolicy(Qt::NoFocus);
  scroll->setWidget(rowsHost);
  outer->addWidget(scroll);
  scroll->hide();

  refuseAllButton = new QPushButton(tr("Refuse all"), this);
  refuseAllButton->setObjectName("refuse");
  refuseAllButton->setFocusPolicy(Qt::NoFocus);
  refuseAllButton->setCursor(Qt::PointingHandCursor);
  outer->addWidget(refuseAllButton, 0, Qt::AlignRight);
  refuseAllButton->hide();
  connect(refuseAllButton, SIGNAL(clicked()), this, SLOT(refuseAll()));

  // The plain notice
  announceCard = new QWidget(this);
  QVBoxLayout* al = new QVBoxLayout(announceCard);
  al->setContentsMargins(0, 0, 0, 0);
  al->setSpacing(10);
  announceBody = new QLabel(announceCard);
  announceBody->setWordWrap(true);
  announceBody->setTextFormat(Qt::RichText);
  // Drains over the time the notice stays, so it is no surprise when it goes
  announceBar = new QProgressBar(announceCard);
  announceBar->setTextVisible(false);
  announceBar->setFixedHeight(4);
  announceBar->setRange(0, 1000);
  announceBar->setValue(1000);
  announceButton = new QPushButton(tr("Disconnect"), announceCard);
  announceButton->setFocusPolicy(Qt::NoFocus);
  announceButton->setCursor(Qt::PointingHandCursor);
  QHBoxLayout* foot = new QHBoxLayout();
  foot->addStretch(1);
  foot->addWidget(announceButton);
  al->addWidget(announceBody);
  al->addWidget(announceBar);
  al->addLayout(foot);
  outer->addWidget(announceCard);
  announceCard->hide();

  announceTimer = new QTimer(this);
  announceTimer->setSingleShot(true);
  tickTimer = new QTimer(this);
  connect(tickTimer, SIGNAL(timeout()), this, SLOT(announceTick()));
  connect(announceTimer, SIGNAL(timeout()), this, SLOT(announceEnded()));
  connect(closeButton, SIGNAL(clicked()), this, SLOT(announceEnded()));
  connect(announceButton, SIGNAL(clicked()), this, SLOT(disconnectClicked()));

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
  // A thin border around the whole window, since it has no frame
  QString css = cardStyleSheet() +
    "PromptWindow { border: 1px solid " +
    QApplication::palette().color(QPalette::Mid).name() + "; }";
  // Setting it raises palette events: only a real change goes on
  if (css == lastStyle || styling)
    return;
  styling = true;
  lastStyle = css;
  setStyleSheet(css);
  styling = false;
}

void PromptWindow::rowTouched()
{
  emit busy();
}

std::vector<quint64> PromptWindow::busyIds() const
{
  std::vector<quint64> ids;
  for (size_t i = 0; i < shown.size(); i++) {
    PromptRow* row = byId.value(shown[i]);
    if (row && row->working())
      ids.push_back(shown[i]);
  }
  return ids;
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

// What the window shows: the questions if there are any, else the notice
void PromptWindow::showMode()
{
  bool asking = !shown.empty();
  bool notice = !asking && announcing && !sessions.empty();

  headingText->setText(asking ? tr("Remote access request") : tr("HeraldVNC"));
  scroll->setVisible(asking);
  closeButton->setVisible(notice);
  announceCard->setVisible(notice);
  refuseAllButton->setVisible(shown.size() > 1);

  if (!asking && !notice) {
    announceTimer->stop();
    tickTimer->stop();
    announcing = false;
    if (isVisible()) {
      hide();
      emit geometryChanged(QRect());
    }
    return;
  }
  // Sized after the layout has the new contents
  QTimer::singleShot(0, this, SLOT(place()));
  if (!isVisible()) {
    show();
    raise();
  }
}

void PromptWindow::announce(const std::vector<Session>& s, int seconds)
{
  if (!shown.empty() || s.empty() || seconds <= 0)
    return;
  announcing = true;
  setSessions(s);
  announceTimer->start(seconds * 1000);
  announceTotal = seconds * 1000;
  announceStart.start();
  announceBar->setValue(1000);
  tickTimer->start(50);
  showMode();
}

void PromptWindow::announceTick()
{
  int left = announceTotal - announceStart.elapsed();
  announceBar->setValue(left <= 0 ? 0 : (int)(1000LL * left / announceTotal));
}

void PromptWindow::setSessions(const std::vector<Session>& s)
{
  sessions = s;
  announceBody->setText(richText(notificationText(sessions, 4), darkPalette()));
  announceButton->setText(sessions.size() > 1 ? tr("Disconnect\u2026") :
                                                 tr("Disconnect"));
  if (announcing)
    showMode();
}

void PromptWindow::announceEnded()
{
  tickTimer->stop();
  announcing = false;
  showMode();
}

void PromptWindow::disconnectClicked()
{
  if (sessions.empty())
    return;
  if (sessions.size() == 1) {
    emit disconnectSession(sessions[0].id);
    announceEnded();
    return;
  }
  QMenu menu;
  for (size_t i = 0; i < sessions.size(); i++) {
    QAction* a = menu.addAction(tr("Disconnect %1 at %2")
      .arg(QString::fromUtf8(displayName(sessions[i]).c_str()))
      .arg(QString::fromUtf8(sessions[i].address.c_str())));
    a->setData((qulonglong)sessions[i].id);
  }
  menu.addSeparator();
  QAction* all = menu.addAction(tr("Disconnect all"));
  QAction* chosen = menu.exec(announceButton->mapToGlobal(
                                QPoint(0, announceButton->height())));
  if (chosen == all)
    emit disconnectAll();
  else if (chosen)
    emit disconnectSession(chosen->data().toULongLong());
}

void PromptWindow::place()
{
  // Bottom right, above the panel, where a notification would be
  QRect area = primaryWorkArea();
  int maxHeight = area.height() - 32;

  // Everyone waiting if it fits; else the rows scroll inside a window as
  // tall as the screen allows, with Refuse all always in reach
  scroll->setMinimumHeight(0);
  scroll->setMaximumHeight(QWIDGETSIZE_MAX);
  if (scroll->isVisible()) {
    int content = rowsHost->sizeHint().height();
    int w = rowsHost->width() > 0 ? rowsHost->width() : width() - 28;
    if (rows->hasHeightForWidth())
      content = rows->heightForWidth(w);
    scroll->setFixedHeight(content);
    adjustSize();
    if (height() > maxHeight) {
      int fit = content - (height() - maxHeight);
      scroll->setFixedHeight(fit < 120 ? 120 : fit);
      adjustSize();
    }
    // Wider by the scroll bar, if there is one: the rows wrap again
  } else {
    adjustSize();
  }
  move(area.right() - width() - 16, area.bottom() - height() - 16);
  emit geometryChanged(geometry());
}

void PromptWindow::update(int defaultMinutes,
                          const std::vector<access::Prompt>& prompts)
{
  bool asking = !shown.empty();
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
        row = new PromptRow(prompts[i].id, rowsHost);
        connect(row, SIGNAL(approve(quint64, int)),
                this, SLOT(rowApproved(quint64, int)));
        connect(row, SIGNAL(refuse(quint64)),
                this, SLOT(rowRefused(quint64)));
        connect(row, SIGNAL(busy()), this, SLOT(rowTouched()));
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
  }

  for (size_t i = 0; i < prompts.size(); i++)
    byId[prompts[i].id]->update(defaultMinutes, prompts[i]);

  bool wasAsking = asking;
  asking = !prompts.empty();
  if (asking) {
    // A question says it all: no notice beside it
    announcing = false;
    announceTimer->stop();
    tickTimer->stop();
  } else if (wasAsking && !sessions.empty() && announceSeconds > 0) {
    // Answered, and someone is in: the same window says so
    announce(sessions, announceSeconds);
    return;
  }
  if (structural || asking != wasAsking || !isVisible())
    showMode();
}
