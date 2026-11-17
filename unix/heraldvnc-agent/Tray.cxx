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
#include <QAction>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QTimer>

#include "Tray.h"

using namespace herald;

// A red dot in the corner of each size, for "someone is connected"
QIcon heraldIcon(bool alert)
{
  static const int sizes[] = {16, 22, 24, 32, 48, 64};
  QIcon icon;
  for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
    int s = sizes[i];
    // Sizes the artwork comes in; the others are scaled from the next up
    int art = s <= 16 ? 16 : (s <= 24 ? 24 : (s <= 32 ? 32 : (s <= 48 ? 48 : 64)));
    QPixmap pix(QString(":/heraldvnc_%1.png").arg(art));
    if (pix.isNull())
      continue;
    if (art != s)
      pix = pix.scaled(s, s, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (alert) {
      QPainter p(&pix);
      p.setRenderHint(QPainter::Antialiasing);
      int d = s * 5 / 12;
      p.setPen(QPen(Qt::white, s >= 32 ? 2 : 1));
      p.setBrush(QColor(0xe5, 0x48, 0x4d));
      p.drawEllipse(s - d - 1, s - d - 1, d, d);
    }
    icon.addPixmap(pix);
  }
  return icon;
}

Tray::Tray()
  : alertShown(false)
{
  normal = heraldIcon(false);
  alert = heraldIcon(true);
  menu = new QMenu();
  connect(menu, SIGNAL(aboutToShow()), this, SLOT(buildMenu()));
  connect(menu, SIGNAL(triggered(QAction*)), this, SLOT(menuAction(QAction*)));

  icon = new QSystemTrayIcon(normal, this);
  icon->setContextMenu(menu);
  icon->setToolTip(tr("HeraldVNC: nobody is connected"));
  icon->show();

  timer = new QTimer(this);
  connect(timer, SIGNAL(timeout()), this, SLOT(blink()));
}

Tray::~Tray()
{
  delete icon;
  delete menu;
}

void Tray::setToolTip(const QString& tip)
{
  icon->setToolTip(tip);
}

void Tray::setSessions(const std::vector<Session>& s)
{
  sessions = s;
  if (sessions.empty()) {
    timer->stop();
    alertShown = false;
  } else if (!timer->isActive()) {
    // Red at once, then blinking
    alertShown = true;
    timer->start(600);
  }
  showIcon();
}

void Tray::setAccess(const agent::AccessState& state)
{
  access = state;
}

void Tray::blink()
{
  alertShown = !alertShown;
  showIcon();
}

void Tray::showIcon()
{
  icon->setIcon((!sessions.empty() && alertShown) ? alert : normal);
}

// The menu is made when it opens: it shows what is true then
void Tray::buildMenu()
{
  menu->clear();

  QAction* title = menu->addAction(sessions.empty() ?
    tr("Nobody is connected") :
    tr("%n remote user(s) connected", "", (int)sessions.size()));
  title->setEnabled(false);
  menu->addSeparator();

  QAction* all = menu->addAction(tr("Disconnect all"));
  all->setData("all");
  all->setEnabled(!sessions.empty());

  // Each remote user: view only or full control, or end it
  QMenu* conns = menu->addMenu(tr("Connections"));
  conns->setEnabled(!sessions.empty());
  for (size_t i = 0; i < sessions.size(); i++) {
    const Session& s = sessions[i];
    QMenu* one = conns->addMenu(tr("%1 at %2")
      .arg(QString::fromUtf8(displayName(s).c_str()))
      .arg(QString::fromUtf8(s.address.c_str())));
    QAction* ctl = one->addAction(s.control ? tr("Make view only") :
                                              tr("Give full control"));
    ctl->setData(QString("client:%1:%2").arg(s.id)
                   .arg(s.control ? agent::ClientViewOnly :
                                    agent::ClientFullControl));
    QAction* off = one->addAction(tr("Disconnect"));
    off->setData(QString("client:%1:%2").arg(s.id).arg(agent::ClientDisconnect));
  }

  // The access mode: the administrator's, and a stricter one for this
  // session if that is allowed
  QMenu* acc = menu->addMenu(tr("Control Session Access"));
  static const char* names[] = {
    "Unattended PC", "Notify Only", "Allow Unless Refused",
    "Require Authorization (view only until approved)",
    "Require Authorization (reject until approved)"
  };
  int admin = (int)access.admin, session = (int)access.session;
  for (int m = admin; m <= (int)access::Mode::RequireReject; m++) {
    QAction* a = acc->addAction(tr(names[m]));
    a->setCheckable(true);
    a->setChecked(m == session);
    a->setData(QString("mode:%1").arg(m));
    a->setEnabled(access.allowRaise && m != session);
  }
  if (!access.waiting.empty()) {
    acc->addSeparator();
    for (size_t i = 0; i < access.waiting.size(); i++) {
      QAction* a = acc->addAction(tr("Give control to %1 at %2")
        .arg(QString::fromUtf8(access.waiting[i].second.user.empty() ?
               "Unknown Remote User" : access.waiting[i].second.user.c_str()))
        .arg(QString::fromUtf8(access.waiting[i].second.address.c_str())));
      a->setData(QString("give:%1").arg(access.waiting[i].first));
    }
  }
}

void Tray::menuAction(QAction* action)
{
  QString d = action->data().toString();
  if (d == "all") {
    emit disconnectAll();
  } else if (d.startsWith("client:")) {
    QStringList p = d.split(':');
    if (p.size() == 3)
      emit setClient(p[1].toULongLong(), p[2].toInt());
  } else if (d.startsWith("mode:")) {
    emit raiseMode(d.mid(5).toInt());
  } else if (d.startsWith("give:")) {
    emit giveControl(d.mid(5).toULongLong());
  }
}
