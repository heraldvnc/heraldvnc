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

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <string.h>

#include <atomic>
#include <string>

#include <core/Configuration.h>
#include <core/LogWriter.h>
#include <core/i18n.h>

#include <rdr/TLSException.h>

#include <rfb/Security.h>
#include <rfb/TLSPriority.h>

using namespace rfb;

static core::LogWriter vlog("TLS");

static const char anonKx[] = "+ANON-ECDH:+ANON-DH";

// Where no system policy loads: TLS 1.2 and 1.3 only, key exchanges with
// forward secrecy (no plain RSA), AEAD ciphers only (no CBC, no SHA-1
// MACs) and no SHA-1 signatures. Anonymous TLS is TLS 1.2 only and gets
// AES-GCM through ANON-DH (no ANON-ECDH suite has an AEAD cipher).
static const char baseline[] =
  "NORMAL:-VERS-ALL:+VERS-TLS1.3:+VERS-TLS1.2:-RSA"
  ":-CIPHER-ALL:+AES-256-GCM:+CHACHA20-POLY1305:+AES-128-GCM"
  ":-MAC-ALL:+AEAD"
  ":-SIGN-RSA-SHA1:-SIGN-ECDSA-SHA1:-SIGN-DSA-SHA1";

// Sets a priority string, saying which part of it is wrong if it is
static int setDirect(gnutls_session_t session, const std::string& prio)
{
  const char* err = nullptr;
  int ret = gnutls_priority_set_direct(session, prio.c_str(), &err);
  if (ret == GNUTLS_E_INVALID_REQUEST && err)
    vlog.error(_("Syntax error in GnuTLS priority string: %s"), err);
  return ret;
}

// The library's default, with the anonymous key exchanges if asked for
static int setDefault(gnutls_session_t session, bool anon)
{
  if (!anon)
    return gnutls_set_default_priority(session);
#if GNUTLS_VERSION_NUMBER >= 0x030603
  const char* err = nullptr;
  return gnutls_set_default_priority_append(session, anonKx, &err, 0);
#else
  // No way to add to the default before 3.6.3: start from what a
  // GnuTLS without a system policy has
  return setDirect(session, std::string("NORMAL:") + anonKx);
#endif
}

void rfb::setTLSPriority(gnutls_session_t session, bool anon)
{
  int ret;

  // The administrator's choice: an error in it is not ours to fix
  const char* custom = Security::GnuTLSPriority;
  if (strcmp(custom, "") != 0) {
    std::string prio = custom;
    if (anon)
      prio += std::string(":") + anonKx;
    ret = setDirect(session, prio);
    if (ret != GNUTLS_E_SUCCESS)
      throw rdr::tls_error(_("Failed to configure GnuTLS priority"), ret);
    return;
  }

  ret = setDefault(session, anon);
  if (ret == GNUTLS_E_SUCCESS)
    return;

  // The default is missing (a system policy file that isn't there), not
  // wrong: use HeraldVNC's baseline. Said once, not on every connection.
  static std::atomic<bool> said(false);
  if (!said.exchange(true))
    vlog.info(_("The system's default TLS priorities could not be "
                  "loaded (%s), using TLS 1.2 or 1.3 with forward secrecy "
                  "and AEAD ciphers only"),
                gnutls_strerror(ret));
  std::string prio = baseline;
  if (anon)
    prio += std::string(":") + anonKx;
  ret = setDirect(session, prio);
  if (ret != GNUTLS_E_SUCCESS)
    throw rdr::tls_error(_("Failed to configure GnuTLS priority"), ret);
}

const char* rfb::tlsBaseline()
{
  return baseline;
}
