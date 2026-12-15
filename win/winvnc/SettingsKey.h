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

// -=- SettingsKey.h
//
// The service's settings, HKLM\SOFTWARE\HeraldVNC\Server, hold the VNC
// password, which anyone with read access can decode. Whatever created
// the key (the server, an installer, reg.exe, a deployment tool), it gets
// the config tool's security every time: Administrators and SYSTEM only.

#ifndef __WINVNC_SETTINGS_KEY_H__
#define __WINVNC_SETTINGS_KEY_H__

namespace winvnc {

  // Creates the key if needed and makes it Administrators and SYSTEM
  // only, its subkeys too. False (and logged) if that can't be done.
  bool lockServiceSettings();

  // Whether the key has a password in it (or may have: it is there
  // but we can't look)
  bool serviceSettingsHavePassword();

}

#endif
