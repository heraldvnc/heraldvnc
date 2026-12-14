/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
 * Copyright 2026 Mike Brady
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

#include <core/Exception.h>
#include <core/LogWriter.h>
#include <core/i18n.h>
#include <core/string.h>

#include <rdr/RandomStream.h>

#ifndef WIN32
#include <errno.h>
#else
#include <windows.h>
#include <bcrypt.h>
#endif

#include <stdexcept>

static core::LogWriter vlog("RandomStream");

using namespace rdr;

// There is no fallback: predictable challenges and keys are worse than a
// failed connection, so without the system's source every read fails

RandomStream::RandomStream()
{
#ifndef WIN32
  fp = fopen("/dev/urandom", "r");
  if (!fp)
    fp = fopen("/dev/random", "r");
  if (!fp)
    vlog.error(_("No system random source available"));
#endif
}

RandomStream::~RandomStream() {
#ifndef WIN32
  if (fp) fclose(fp);
#endif
}

bool RandomStream::fillBuffer() {
#ifdef WIN32
  // The system's preferred generator: no key container, no handle
  NTSTATUS status = BCryptGenRandom(nullptr, (uint8_t*)end, (ULONG)availSpace(),
                                    BCRYPT_USE_SYSTEM_PREFERRED_RNG);
  if (status < 0)
    throw std::runtime_error(core::format(
      "%s: 0x%lx", _("Failed to generate random data"), (unsigned long)status));
  end += availSpace();
#else
  if (!fp)
    throw std::runtime_error(_("No system random source available"));
  size_t n = fread((uint8_t*)end, 1, availSpace(), fp);
  if (n <= 0)
    throw core::posix_error(_("Failed to generate random data"), errno);
  end += n;
#endif

  return true;
}
