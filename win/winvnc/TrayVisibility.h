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

// -=- TrayVisibility.h
//
// Windows 11 hides new tray icons in the overflow menu unless the user
// chooses otherwise. While anyone is connected, the blinking tray icon
// must be on the taskbar (D53), so we mark ours as shown for that time
// and put the user's choice back afterwards.
//
// Windows keeps the choice per program in
// HKCU\Control Panel\NotifyIconSettings\<id>, value IsPromoted. That key
// isn't documented, so everything here is best effort: if it isn't there
// (Windows 10, a future Windows), nothing happens. What we changed is
// remembered in HKCU\Software\HeraldVNC\Tray, so it is put back even if
// the agent stopped while someone was connected.

#ifndef __WINVNC_TRAY_VISIBILITY_H__
#define __WINVNC_TRAY_VISIBILITY_H__

namespace winvnc {

  class TrayVisibility {
  public:
    TrayVisibility();

    // Call regularly: shows our icon while connected is true, and puts
    // the user's choice back once it's false
    void update(bool connected);

  private:
    bool showIcon();
    void restore();

    bool shown;   // we have changed something that isn't put back yet
    bool warned;  // logged that our icon's setting couldn't be found
  };

}

#endif
