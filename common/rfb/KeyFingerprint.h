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
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301,
 * USA.
 */

// -=- KeyFingerprint.h
//
// How an RSA-AES server key is shown to people, the same in the server
// (its settings tool and log) and in the viewer (the first-connection
// question), so that the two can be compared (D94). KEY is the key as the
// server sends it: its length in bits (U32), then the modulus and the
// exponent, each as many bytes as the modulus.

#ifndef __RFB_KEYFINGERPRINT_H__
#define __RFB_KEYFINGERPRINT_H__

#include <stdint.h>
#include <string>

#include <nettle/sha1.h>
#include <nettle/sha2.h>
#include <nettle/version.h>

#include <core/string.h>

namespace rfb {

  // The short form, as RealVNC shows it: the first 8 bytes of the SHA-1,
  // as 2d-53-07-93-f2-ab-2a-09
  inline std::string keyFingerprintShort(const uint8_t* key, size_t length)
  {
    struct sha1_ctx ctx;
    uint8_t d[SHA1_DIGEST_SIZE];

    sha1_init(&ctx);
    sha1_update(&ctx, length, key);
#if NETTLE_VERSION_MAJOR >= 4
    sha1_digest(&ctx, d);
#else
    sha1_digest(&ctx, SHA1_DIGEST_SIZE, d);
#endif
    return core::format("%02x-%02x-%02x-%02x-%02x-%02x-%02x-%02x",
                        d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
  }

  // The full SHA-256, written as ssh writes key fingerprints: "SHA256:"
  // and the digest in base64 without padding
  inline std::string keyFingerprintSHA256(const uint8_t* key, size_t length)
  {
    static const char b64[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    struct sha256_ctx ctx;
    uint8_t d[SHA256_DIGEST_SIZE];
    std::string out = "SHA256:";

    sha256_init(&ctx);
    sha256_update(&ctx, length, key);
#if NETTLE_VERSION_MAJOR >= 4
    sha256_digest(&ctx, d);
#else
    sha256_digest(&ctx, SHA256_DIGEST_SIZE, d);
#endif
    for (size_t i = 0; i < sizeof(d); i += 3) {
      uint32_t v = d[i] << 16;
      if (i + 1 < sizeof(d))
        v |= d[i + 1] << 8;
      if (i + 2 < sizeof(d))
        v |= d[i + 2];
      out += b64[(v >> 18) & 63];
      out += b64[(v >> 12) & 63];
      if (i + 1 < sizeof(d))
        out += b64[(v >> 6) & 63];
      if (i + 2 < sizeof(d))
        out += b64[v & 63];
    }
    return out;
  }

}

#endif
