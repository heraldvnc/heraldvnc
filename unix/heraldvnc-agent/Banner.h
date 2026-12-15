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
// -=- Banner.h
//
// A thin banner across the top of every monitor for as long as anyone is
// connected (HV-NOT-6, 7), like the classification banners on government
// PCs. A dock window that reserves its space, so nothing sits under it; a
// click offers Disconnect.

#ifndef __HERALD_BANNER_H__
#define __HERALD_BANNER_H__

#include <vector>

#include <QObject>
#include <QPoint>
#include <QRect>
#include <QWidget>

#include <herald/Notification.h>

class QTimer;

class BannerBar : public QWidget {
  Q_OBJECT

public:
  BannerBar(const QRect& screen, int size, bool reserve);

  // Who is connected; the text names as many as fit, then counts the rest
  void setSessions(const std::vector<herald::Session>& sessions);
  void setSize(int size);
  // Back on top of everything (an unmanaged banner has to keep its place)
  void keepOnTop();
  bool onScreen(const QRect& screen) const { return screen_ == screen; }

signals:
  void clicked(const QPoint& globalPos);

protected:
  void paintEvent(QPaintEvent* e) override;
  void mouseReleaseEvent(QMouseEvent* e) override;

private:
  void reserveSpace();

  QRect screen_;
  int size_;
  bool reserve_;
  std::vector<herald::Session> sessions;
};

// Keeps one banner on each screen, as screens come and go
class Banners : public QObject {
  Q_OBJECT

public:
  Banners();

  void setSize(int size);
  void setSessions(const std::vector<herald::Session>& sessions);
  // Shown while there are sessions (and it is enabled)
  void setEnabled(bool enabled);
  // Reserve the space at the top, or float above everything
  void setReserveSpace(bool reserve);

signals:
  void clicked(const QPoint& globalPos, QWidget* banner);

private slots:
  void sync();
  void barClicked(const QPoint& globalPos);

private:
  void clear();

  std::vector<BannerBar*> bars;
  std::vector<herald::Session> sessions;
  int size;
  bool enabled;
  bool reserve;
  QTimer* watch;
};

#endif
