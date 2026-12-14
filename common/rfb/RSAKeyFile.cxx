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

#ifndef HAVE_NETTLE
#error "This source should not be compiled without HAVE_NETTLE defined"
#endif

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#ifdef WIN32
#include <io.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#endif

#include <stdexcept>
#include <vector>

#include <nettle/base64.h>
#include <nettle/bignum.h>
#include <nettle/rsa.h>

#include <core/Exception.h>
#include <core/i18n.h>
#include <core/string.h>

#include <rdr/RandomStream.h>

#include <rfb/RSAKeyFile.h>

using namespace rfb;

static void randomBytes(void* ctx, size_t length, uint8_t* dst)
{
  rdr::RandomStream* rs = (rdr::RandomStream*)ctx;
  if (!rs->hasData(length))
    throw std::runtime_error(_("Failed to generate random data"));
  rs->readBytes(dst, length);
}

// DER: a length, short form below 128, else 0x80 + the number of bytes
static void derLength(std::vector<uint8_t>* out, size_t len)
{
  if (len < 0x80) {
    out->push_back(len);
    return;
  }
  std::vector<uint8_t> bytes;
  while (len) {
    bytes.insert(bytes.begin(), len & 0xff);
    len >>= 8;
  }
  out->push_back(0x80 | bytes.size());
  out->insert(out->end(), bytes.begin(), bytes.end());
}

// DER: a non-negative INTEGER, with a leading zero byte where the top bit
// is set (else it would read as negative)
static void derInteger(std::vector<uint8_t>* out, const mpz_t v)
{
  std::vector<uint8_t> bytes(nettle_mpz_sizeinbase_256_u(v));
  nettle_mpz_get_str_256(bytes.size(), bytes.data(), v);
  if (bytes.empty() || (bytes[0] & 0x80))
    bytes.insert(bytes.begin(), 0);
  out->push_back(0x02);
  derLength(out, bytes.size());
  out->insert(out->end(), bytes.begin(), bytes.end());
}

void rfb::generateRSAKeyFile(const char* path, unsigned bits)
{
  struct rsa_public_key pub;
  struct rsa_private_key key;
  rdr::RandomStream rs;
  std::vector<uint8_t> body, der;
  mpz_t version;

  rsa_public_key_init(&pub);
  rsa_private_key_init(&key);
  mpz_set_ui(pub.e, 65537);
  if (!rsa_generate_keypair(&pub, &key, &rs, randomBytes, nullptr, nullptr,
                            bits, 0)) {
    rsa_public_key_clear(&pub);
    rsa_private_key_clear(&key);
    throw std::runtime_error(_("Failed to generate an RSA key"));
  }

  // PKCS#1 RSAPrivateKey: version, n, e, d, p, q, d mod (p-1),
  // d mod (q-1), q^-1 mod p
  mpz_init_set_ui(version, 0);
  derInteger(&body, version);
  mpz_clear(version);
  derInteger(&body, pub.n);
  derInteger(&body, pub.e);
  derInteger(&body, key.d);
  derInteger(&body, key.p);
  derInteger(&body, key.q);
  derInteger(&body, key.a);
  derInteger(&body, key.b);
  derInteger(&body, key.c);
  rsa_public_key_clear(&pub);
  rsa_private_key_clear(&key);
  der.push_back(0x30);
  derLength(&der, body.size());
  der.insert(der.end(), body.begin(), body.end());
  for (uint8_t& b : body)
    b = 0;

  std::vector<char> b64(BASE64_ENCODE_RAW_LENGTH(der.size()));
  base64_encode_raw((char*)b64.data(), der.size(), der.data());
  for (uint8_t& b : der)
    b = 0;
  std::string pem = "-----BEGIN RSA PRIVATE KEY-----\n";
  for (size_t i = 0; i < b64.size(); i += 64) {
    pem.append(b64.data() + i, b64.size() - i < 64 ? b64.size() - i : 64);
    pem += '\n';
  }
  pem += "-----END RSA PRIVATE KEY-----\n";
  for (char& c : b64)
    c = 0;

  // Never over an existing file, and on Unix readable by its owner only
  // from the start
#ifdef WIN32
  int fd = _open(path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
                 _S_IREAD | _S_IWRITE);
#else
  int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
#endif
  if (fd < 0)
    throw core::posix_error(
      core::format(_("Failed to create \"%s\""), path), errno);
  FILE* f = fdopen(fd, "wb");
  if (!f) {
    int err = errno;
    close(fd);
    throw core::posix_error(
      core::format(_("Failed to create \"%s\""), path), err);
  }
  bool ok = fwrite(pem.data(), 1, pem.size(), f) == pem.size();
  ok = (fclose(f) == 0) && ok;
  for (char& c : pem)
    c = 0;
  if (!ok) {
    remove(path);
    throw core::posix_error(
      core::format(_("Failed writing to \"%s\""), path), errno);
  }
}
