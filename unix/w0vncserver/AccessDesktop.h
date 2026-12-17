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

// -=- AccessDesktop.h
//
// What both Wayland desktops share for the access modes: when the agent
// is in use, HeraldAccess decides every connection (HV-APP-2...5), as
// on X11.

#ifndef __W0_ACCESS_DESKTOP_H__
#define __W0_ACCESS_DESKTOP_H__

#include <rfb/SDesktop.h>

#include <HeraldAccess.h>

class AccessDesktop : public rfb::SDesktop {
public:
  AccessDesktop() : herald(nullptr) {}

  void setAccess(HeraldAccess* a) { herald = a; }

  bool decidesAccess() const override { return herald != nullptr; }
  void connectionClosed(rfb::SConnection* conn) override {
    if (herald)
      herald->connectionClosed(conn);
  }

protected:
  HeraldAccess* herald;
};

#endif
