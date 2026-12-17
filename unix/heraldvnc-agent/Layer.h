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

// -=- Layer.h
//
// On Wayland a window can't place itself or stay above the others: the
// banner and the notice are layer-shell surfaces there (LayerShellQt),
// which KWin and the wlroots compositors keep where we ask. Without
// LayerShellQt they stay plain windows, wherever the compositor puts
// them, and the agent says so once in the log.

#ifndef __HERALD_LAYER_H__
#define __HERALD_LAYER_H__

#include <QRect>

class QWidget;

namespace layer {

  // A Wayland session (the X11 code then does nothing)
  bool onWayland();

  // A banner across the top of the screen at that geometry, above
  // fullscreen windows, or keeping its height free when it reserves
  // its space. Call after winId() and before the first show(), and
  // again when the height changes.
  void banner(QWidget* w, const QRect& screen, int height, bool reserve);

  // The notice and the prompt: bottom right of the primary screen,
  // above the panel, the given distance from the edges
  void corner(QWidget* w, int margin);

}

#endif
