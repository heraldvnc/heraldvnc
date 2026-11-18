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

// -=- ProfileDialog.h
//
// Picks one of the three security profiles (D74) for the settings tool's
// "Apply a profile" button.

#ifndef __VNCCONFIG_PROFILEDIALOG_H__
#define __VNCCONFIG_PROFILEDIALOG_H__

#include <rfb_win32/Dialog.h>

#include <herald/Setup.h>

namespace rfb {
  namespace win32 {

    class ProfileDialog : public Dialog {
    public:
      ProfileDialog();
      bool showDialog(HWND owner = nullptr);
      void initDialog() override;
      bool onOk() override;

      herald::setup::Profile chosen;
    };

  };
};

#endif
