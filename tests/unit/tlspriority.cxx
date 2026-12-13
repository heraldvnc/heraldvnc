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

// The TLS priorities the server and the viewer set (rfb/TLSPriority).
// Under Wine this uses the GnuTLS DLL the Windows build ships, whose
// default can't be loaded there: the fallback is what makes the
// handshakes below work.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <deque>
#include <stdexcept>

#include <gnutls/gnutls.h>

#include <gtest/gtest.h>

#include <core/Configuration.h>

#include <rdr/TLSException.h>

#include <rfb/Security.h>
#include <rfb/TLSPriority.h>

namespace {

// One direction of an in-memory connection
typedef std::deque<unsigned char> Pipe;

struct End {
  Pipe* in;
  Pipe* out;
  gnutls_session_t session;
};

ssize_t push(gnutls_transport_ptr_t p, const void* data, size_t len)
{
  End* e = (End*)p;
  const unsigned char* d = (const unsigned char*)data;
  e->out->insert(e->out->end(), d, d + len);
  return len;
}

ssize_t pull(gnutls_transport_ptr_t p, void* data, size_t len)
{
  End* e = (End*)p;
  if (e->in->empty()) {
    gnutls_transport_set_errno(e->session, EAGAIN);
    return -1;
  }
  size_t n = std::min(len, e->in->size());
  std::copy(e->in->begin(), e->in->begin() + n, (unsigned char*)data);
  e->in->erase(e->in->begin(), e->in->begin() + n);
  return n;
}

// What a handshake ended with
struct Result {
  gnutls_protocol_t version;
  gnutls_kx_algorithm_t kx;
  gnutls_cipher_algorithm_t cipher;
};

// True where the system's default priority can't load and the baseline
// is in use (the Windows builds)
bool fallbackInUse()
{
  gnutls_session_t s;
  gnutls_init(&s, GNUTLS_SERVER);
  int r = gnutls_set_default_priority(s);
  gnutls_deinit(s);
  return r != GNUTLS_E_SUCCESS;
}

// A client and a server, both anonymous, the server with the DH
// parameters the real one has, both with their priorities from
// setTLSPriority unless clientPrio is given; true if the handshake
// completes. expectFail: a failed handshake is what the test wants.
bool handshake(Result* res = nullptr, const char* clientPrio = nullptr,
               bool expectFail = false)
{
  Pipe toServer, toClient;
  End client = { &toClient, &toServer, nullptr };
  End server = { &toServer, &toClient, nullptr };
  gnutls_anon_client_credentials_t ccred;
  gnutls_anon_server_credentials_t scred;
  bool ok = false;

  gnutls_init(&client.session, GNUTLS_CLIENT | GNUTLS_NONBLOCK);
  gnutls_init(&server.session, GNUTLS_SERVER | GNUTLS_NONBLOCK);
  gnutls_anon_allocate_client_credentials(&ccred);
  gnutls_anon_allocate_server_credentials(&scred);
  gnutls_anon_set_server_known_dh_params(scred, GNUTLS_SEC_PARAM_MEDIUM);
  try {
    if (clientPrio) {
      if (gnutls_priority_set_direct(client.session, clientPrio,
                                     nullptr) != GNUTLS_E_SUCCESS)
        throw std::runtime_error("bad client priority");
    } else {
      rfb::setTLSPriority(client.session, true);
    }
    rfb::setTLSPriority(server.session, true);
    gnutls_credentials_set(client.session, GNUTLS_CRD_ANON, ccred);
    gnutls_credentials_set(server.session, GNUTLS_CRD_ANON, scred);
    for (End* e : { &client, &server }) {
      gnutls_transport_set_ptr(e->session, e);
      gnutls_transport_set_push_function(e->session, push);
      gnutls_transport_set_pull_function(e->session, pull);
    }
    bool cdone = false, sdone = false;
    for (int i = 0; i < 100 && !(cdone && sdone); i++) {
      if (!cdone) {
        int r = gnutls_handshake(client.session);
        if (r == GNUTLS_E_SUCCESS)
          cdone = true;
        else if (gnutls_error_is_fatal(r))
          throw std::runtime_error(std::string("client: ") +
                                   gnutls_strerror(r));
      }
      if (!sdone) {
        int r = gnutls_handshake(server.session);
        if (r == GNUTLS_E_SUCCESS)
          sdone = true;
        else if (gnutls_error_is_fatal(r))
          throw std::runtime_error(std::string("server: ") +
                                   gnutls_strerror(r));
      }
    }
    ok = cdone && sdone;
    if (ok && res) {
      res->version = gnutls_protocol_get_version(server.session);
      res->kx = gnutls_kx_get(server.session);
      res->cipher = gnutls_cipher_get(server.session);
    }
  } catch (std::exception& e) {
    if (!expectFail)
      ADD_FAILURE() << e.what();
  }
  gnutls_deinit(client.session);
  gnutls_deinit(server.session);
  gnutls_anon_free_client_credentials(ccred);
  gnutls_anon_free_server_credentials(scred);
  return ok;
}

class TLSPriority : public ::testing::Test {
protected:
  void TearDown() override { rfb::Security::GnuTLSPriority.setParam(""); }
};

}

TEST_F(TLSPriority, saysWhetherTheDefaultLoads)
{
  // Not a check: shows which path the tests below take on this platform
  printf("GnuTLS %s: the default priority %s\n", gnutls_check_version(nullptr),
         fallbackInUse() ? "doesn't load (baseline in use)" : "loads");
}

TEST_F(TLSPriority, baselineParses)
{
  gnutls_priority_t p;
  const char* err = nullptr;
  ASSERT_EQ(gnutls_priority_init(&p, rfb::tlsBaseline(), &err),
            GNUTLS_E_SUCCESS) << (err ? err : "");
  gnutls_priority_deinit(p);
}

TEST_F(TLSPriority, setsTheDefaultWithoutAnon)
{
  gnutls_session_t s;
  gnutls_init(&s, GNUTLS_CLIENT);
  EXPECT_NO_THROW(rfb::setTLSPriority(s, false));
  gnutls_deinit(s);
}

TEST_F(TLSPriority, anonymousHandshake)
{
  Result r = {};
  ASSERT_TRUE(handshake(&r));
  EXPECT_TRUE(r.kx == GNUTLS_KX_ANON_ECDH || r.kx == GNUTLS_KX_ANON_DH)
    << gnutls_kx_get_name(r.kx);
}

// The baseline, where it is in use: anonymous TLS (Apache Guacamole's
// TLSPlain) gets TLS 1.2 with an AEAD cipher, and old clients are refused

TEST_F(TLSPriority, baselineAnonymousIsTLS12WithAEAD)
{
  if (!fallbackInUse())
    GTEST_SKIP() << "the system's default is in use";
  Result r = {};
  ASSERT_TRUE(handshake(&r));
  EXPECT_EQ(r.version, GNUTLS_TLS1_2);
  EXPECT_EQ(r.kx, GNUTLS_KX_ANON_DH);
  EXPECT_TRUE(r.cipher == GNUTLS_CIPHER_AES_256_GCM ||
              r.cipher == GNUTLS_CIPHER_AES_128_GCM)
    << gnutls_cipher_get_name(r.cipher);
}

TEST_F(TLSPriority, baselineRefusesTLS10And11)
{
  if (!fallbackInUse())
    GTEST_SKIP() << "the system's default is in use";
  EXPECT_FALSE(handshake(nullptr,
                         "NORMAL:-VERS-ALL:+VERS-TLS1.1:+VERS-TLS1.0"
                         ":+ANON-ECDH:+ANON-DH", true));
}

TEST_F(TLSPriority, baselineRefusesCBC)
{
  if (!fallbackInUse())
    GTEST_SKIP() << "the system's default is in use";
  EXPECT_FALSE(handshake(nullptr,
                         "NORMAL:-VERS-TLS1.3:-CIPHER-ALL:+AES-128-CBC"
                         ":+AES-256-CBC:-MAC-ALL:+SHA1:+SHA256"
                         ":+ANON-ECDH:+ANON-DH", true));
}

TEST_F(TLSPriority, customPriorityIsUsed)
{
  rfb::Security::GnuTLSPriority.setParam("NORMAL:-VERS-ALL:+VERS-TLS1.2");
  ASSERT_TRUE(handshake());
}

TEST_F(TLSPriority, badCustomPriorityIsAnError)
{
  rfb::Security::GnuTLSPriority.setParam("NO-SUCH-KEYWORD");
  gnutls_session_t s;
  gnutls_init(&s, GNUTLS_SERVER);
  EXPECT_THROW(rfb::setTLSPriority(s, true), rdr::tls_error);
  gnutls_deinit(s);
}
