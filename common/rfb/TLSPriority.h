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

//
// TLSPriority.h
//
// Chooses the ciphers and key exchanges of a TLS session, for the server
// and the viewer alike.
//

#ifndef __RFB_TLSPRIORITY_H__
#define __RFB_TLSPRIORITY_H__

#include <gnutls/gnutls.h>

namespace rfb {

  // The GnuTLSPriority setting when it is set (an error in it is an
  // error), otherwise the library's default; with anon, the anonymous key
  // exchanges are added. A GnuTLS built to take its default from a system
  // policy file can't load that default where the file doesn't exist (the
  // Windows builds: there is no such file there), and then a stricter
  // baseline than the library's own "NORMAL" is used instead: TLS 1.2 and
  // 1.3, forward secrecy, AEAD ciphers. Throws rdr::tls_error if no
  // priority could be set.
  void setTLSPriority(gnutls_session_t session, bool anon);

  // That baseline, as a GnuTLS priority string
  const char* tlsBaseline();

}

#endif
