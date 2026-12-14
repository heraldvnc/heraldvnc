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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include "resource.h"
#include "ProfileDialog.h"

#include <core/i18n.h>

using namespace rfb;
using namespace win32;

ProfileDialog::ProfileDialog()
  : Dialog(GetModuleHandle(nullptr)), chosen(herald::setup::Profile::Standard)
{
}

bool ProfileDialog::showDialog(HWND owner)
{
  return Dialog::showDialog(MAKEINTRESOURCE(IDD_PROFILE), owner);
}

void ProfileDialog::initDialog()
{
  setItemChecked(IDC_PROFILE_LOCKED, false);
  setItemChecked(IDC_PROFILE_STANDARD, true);
  setItemChecked(IDC_PROFILE_LEGACY, false);
  setItemString(IDC_PROFILE_NOTE,
                _("A profile sets the access mode and the ways to log in. "
                  "It does not set or remove any password: the Security "
                  "page does that."));
}

bool ProfileDialog::onOk()
{
  if (isItemChecked(IDC_PROFILE_LOCKED))
    chosen = herald::setup::Profile::Locked;
  else if (isItemChecked(IDC_PROFILE_LEGACY))
    chosen = herald::setup::Profile::Legacy;
  else
    chosen = herald::setup::Profile::Standard;
  return true;
}
