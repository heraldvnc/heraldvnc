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
// -=- Tray.h
//
// The tray icon: red and blinking while anyone is connected (HV-NOT-3),
// with the menu: Disconnect all, the connections (view only or full control,
// disconnect), and Control Session Access (a stricter mode for this session,
// and giving control to whoever waits for it).

#ifndef __HERALD_TRAY_H__
#define __HERALD_TRAY_H__

#include <vector>

#include <QIcon>
#include <QObject>
#include <QSystemTrayIcon>

#include <herald/AgentProtocol.h>
#include <herald/Notification.h>

class QAction;
class QMenu;
class QTimer;

class Tray : public QObject {
  Q_OBJECT

public:
  Tray();
  ~Tray();

  void setSessions(const std::vector<herald::Session>& sessions);
  void setToolTip(const QString& tip);
  void setAccess(const herald::agent::AccessState& state);

signals:
  void disconnectAll();
  void setClient(quint64 id, int status);
  void giveControl(quint64 id);
  void raiseMode(int mode);

private slots:
  void blink();
  void buildMenu();
  void menuAction(QAction* action);

private:
  void showIcon();

  QSystemTrayIcon* icon;
  QMenu* menu;
  QTimer* timer;
  QIcon normal, alert;
  std::vector<herald::Session> sessions;
  herald::agent::AccessState access;
  bool alertShown;
};

// The program's icon (and the red one)
QIcon heraldIcon(bool alert);

#endif
