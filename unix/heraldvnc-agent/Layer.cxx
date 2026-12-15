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

#include <QWidget>

#if QT_VERSION >= 0x050000
#include <QGuiApplication>
#include <QScreen>
#include <QWindow>
#endif

#ifdef HAVE_LAYERSHELLQT
#include <LayerShellQt/Window>
#endif

#include "Layer.h"

bool layer::onWayland()
{
#if QT_VERSION >= 0x050000
  return QGuiApplication::platformName().startsWith("wayland");
#else
  return false;
#endif
}

#ifdef HAVE_LAYERSHELLQT

static LayerShellQt::Window* surfaceOf(QWidget* w)
{
  if (!layer::onWayland())
    return nullptr;
  w->winId();
  QWindow* win = w->windowHandle();
  return win ? LayerShellQt::Window::get(win) : nullptr;
}

void layer::banner(QWidget* w, const QRect& screen, int height,
                   bool reserve)
{
  LayerShellQt::Window* s = surfaceOf(w);
  if (!s)
    return;

  // The screen at that geometry
  QList<QScreen*> screens = QGuiApplication::screens();
  for (int i = 0; i < screens.size(); i++) {
    if (screens[i]->geometry() == screen)
      w->windowHandle()->setScreen(screens[i]);
  }

  s->setScope("heraldvnc-banner");
  s->setAnchors(LayerShellQt::Window::Anchors(
    LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorLeft |
    LayerShellQt::Window::AnchorRight));
  s->setDesiredSize(QSize(0, height));
  s->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
  // Reserving: like a panel, windows (maximized ones too) keep below it,
  // and a fullscreen one covers it. Not reserving: over everything, the
  // windows under it untouched.
  if (reserve) {
    s->setLayer(LayerShellQt::Window::LayerTop);
    s->setExclusiveZone(height);
  } else {
    s->setLayer(LayerShellQt::Window::LayerOverlay);
    s->setExclusiveZone(0);
  }
}

void layer::corner(QWidget* w, int margin)
{
  LayerShellQt::Window* s = surfaceOf(w);
  if (!s)
    return;

  QScreen* primary = QGuiApplication::primaryScreen();
  if (primary)
    w->windowHandle()->setScreen(primary);

  s->setScope("heraldvnc-notice");
  s->setAnchors(LayerShellQt::Window::Anchors(
    LayerShellQt::Window::AnchorBottom | LayerShellQt::Window::AnchorRight));
  s->setMargins(QMargins(0, 0, margin, margin));
  s->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
  // Over fullscreen windows too: someone is asking, or is in
  s->setLayer(LayerShellQt::Window::LayerOverlay);
  s->setExclusiveZone(0);
}

#else

static void plainWindows()
{
  static bool said = false;
  if (said || !layer::onWayland())
    return;
  said = true;
  fprintf(stderr, "heraldvnc-agent: built without LayerShellQt: the "
                  "banner and the notice are ordinary windows on Wayland, "
                  "placed by the compositor\n");
}

void layer::banner(QWidget*, const QRect&, int, bool)
{
  plainWindows();
}

void layer::corner(QWidget*, int)
{
  plainWindows();
}

#endif
