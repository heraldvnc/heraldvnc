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
// -=- PromptWindow.h
//
// The one window in the bottom right corner (HV-APP-2...5, 17, HV-NOT-1, 2).
// When a remote user needs an answer it is the prompt: everyone waiting,
// each with Approve and Refuse, a countdown, and for Require Authorization
// the approval period. When nothing needs answering it is the plain notice
// ("This computer is being remotely controlled by: ...") with Disconnect,
// for a few seconds: after an approval too, as the confirmation. It never
// takes the keyboard focus, so someone typing can't answer it by accident,
// and it follows the desktop's colors, light or dark.

#ifndef __HERALD_PROMPT_WINDOW_H__
#define __HERALD_PROMPT_WINDOW_H__

#include <vector>

#include <QComboBox>
#include <QFrame>
#include <QMap>
#include <QString>
#include <QElapsedTimer>
#include <QWidget>

#include <herald/AccessController.h>
#include <herald/Notification.h>

class QLabel;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QTimer;
class QToolButton;
class QVBoxLayout;

// The approval list: tells when it is open
class PeriodCombo : public QComboBox {
  Q_OBJECT

public:
  explicit PeriodCombo(QWidget* parent) : QComboBox(parent), open_(false) {}
  bool isOpen() const { return open_; }

  void showPopup() override { open_ = true; QComboBox::showPopup(); }
  void hidePopup() override { open_ = false; QComboBox::hidePopup(); }

private:
  bool open_;
};

// One remote user waiting
class PromptRow : public QFrame {
  Q_OBJECT

public:
  PromptRow(quint64 id, QWidget* parent);

  quint64 id() const { return id_; }
  void update(int defaultMinutes, const herald::access::Prompt& p);
  // The user is working here: the list is open, or a custom period is
  // being set (for a while after the last change)
  bool working() const;

signals:
  void approve(quint64 id, int minutes);
  void refuse(quint64 id);
  // Something was chosen: say so at once, not at the next heartbeat
  void busy();

private slots:
  void approveClicked();
  void refuseClicked();
  void periodChanged(int index);
  void touch();

private:
  int minutes() const;

  quint64 id_;
  QLabel* title;
  QLabel* address;
  QLabel* detail;
  QProgressBar* bar;
  QWidget* periodBox;
  PeriodCombo* period;
  QWidget* customBox;
  QSpinBox* hours;
  QSpinBox* mins;
  QPushButton* approveButton;
  QPushButton* refuseButton;
  int total;
  bool periodSet;
  QElapsedTimer touched;
  bool touchedSet;
};

class PromptWindow : public QWidget {
  Q_OBJECT

public:
  PromptWindow();

  // The current questions; none hides the window (or shows the notice)
  void update(int defaultMinutes,
              const std::vector<herald::access::Prompt>& prompts);

  // The notice, for this many seconds, unless a question is showing (then
  // the question says it); and who is connected now
  void announce(const std::vector<herald::Session>& sessions, int seconds);
  void setSessions(const std::vector<herald::Session>& sessions);
  // How long the notice shows after the last question is answered (0: not)
  void setAnnounceSeconds(int seconds) { announceSeconds = seconds; }
  bool prompting() const { return !shown.empty(); }
  // The prompts the user is working in right now
  std::vector<quint64> busyIds() const;

signals:
  // minutes: how long an approval lasts
  void answered(quint64 id, bool approve, int minutes);
  // Where the window is now (a null rectangle when it is hidden), so the
  // toast can stay clear of it
  void geometryChanged(const QRect& rect);
  // A prompt is being worked in: tell the server now
  void busy();
  void disconnectSession(quint64 id);
  void disconnectAll();

private slots:
  void rowApproved(quint64 id, int minutes);
  void rowRefused(quint64 id);
  void refuseAll();
  void place();
  void disconnectClicked();
  void announceEnded();
  void announceTick();
  void rowTouched();

private:
  void applyStyle();
  void changeEvent(QEvent* e) override;
  void showMode();

  QVBoxLayout* rows;
  QWidget* rowsHost;
  QScrollArea* scroll;
  QLabel* headingText;
  QToolButton* closeButton;
  QWidget* announceCard;
  QLabel* announceBody;
  QPushButton* announceButton;
  QTimer* announceTimer;
  QTimer* tickTimer;
  QProgressBar* announceBar;
  QElapsedTimer announceStart;
  int announceTotal;
  std::vector<herald::Session> sessions;
  int announceSeconds;
  bool announcing;
  QPushButton* refuseAllButton;
  QMap<quint64, PromptRow*> byId;
  std::vector<quint64> shown;
  QString lastStyle;
  bool styling;
};

#endif
