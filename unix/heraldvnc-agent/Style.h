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
// -=- Style.h
//
// What the agent's windows share: the card look, in the desktop's own
// colors, and where the screens are.

#ifndef __HERALD_STYLE_H__
#define __HERALD_STYLE_H__

#include <vector>

#include <QRect>
#include <QString>

#include <herald/Notification.h>

// The style sheet for the prompt and the toast (flat, rounded, quiet)
QString cardStyleSheet();

// The usable area of the primary screen (without panels), and every
// screen's whole area
QRect primaryWorkArea();
std::vector<QRect> screenRects();

// The text runs as rich text: the alert pieces in red
QString richText(const std::vector<herald::TextRun>& runs, bool dark);

// Whether the desktop's palette is a dark one
bool darkPalette();

#endif
