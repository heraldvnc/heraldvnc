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
// Asks the local user about remote users (HV-APP-2...5, 17): one small
// window listing everyone waiting, each with Approve and Refuse, a
// countdown, and for Require Authorization the approval period. It never
// takes the keyboard focus, so someone typing can't answer it by accident.
// It follows the desktop's colors, light or dark.

#ifndef __HERALD_PROMPT_WINDOW_H__
#define __HERALD_PROMPT_WINDOW_H__

#include <vector>

#include <QFrame>
#include <QMap>
#include <QString>
#include <QWidget>

#include <herald/AccessController.h>

class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QVBoxLayout;

// One remote user waiting
class PromptRow : public QFrame {
  Q_OBJECT

public:
  PromptRow(quint64 id, QWidget* parent);

  quint64 id() const { return id_; }
  void update(int defaultMinutes, const herald::access::Prompt& p);

signals:
  void approve(quint64 id, int minutes);
  void refuse(quint64 id);

private slots:
  void approveClicked();
  void refuseClicked();
  void periodChanged(int index);

private:
  int minutes() const;

  quint64 id_;
  QLabel* title;
  QLabel* address;
  QLabel* detail;
  QProgressBar* bar;
  QWidget* periodBox;
  QComboBox* period;
  QWidget* customBox;
  QSpinBox* hours;
  QSpinBox* mins;
  QPushButton* approveButton;
  QPushButton* refuseButton;
  int total;
  bool periodSet;
};

class PromptWindow : public QWidget {
  Q_OBJECT

public:
  PromptWindow();

  // The current questions; none hides the window
  void update(int defaultMinutes,
              const std::vector<herald::access::Prompt>& prompts);

signals:
  // minutes: how long an approval lasts
  void answered(quint64 id, bool approve, int minutes);

private slots:
  void rowApproved(quint64 id, int minutes);
  void rowRefused(quint64 id);
  void refuseAll();
  void place();

private:
  void applyStyle();
  void changeEvent(QEvent* e) override;

  QVBoxLayout* rows;
  QPushButton* refuseAllButton;
  QMap<quint64, PromptRow*> byId;
  std::vector<quint64> shown;
  QString lastStyle;
  bool styling;
};

#endif
