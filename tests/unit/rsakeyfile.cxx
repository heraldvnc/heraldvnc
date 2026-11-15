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

#include <stdio.h>
#include <string.h>
#include <time.h>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <nettle/base64.h>
#include <nettle/rsa.h>

#include <rfb/RSAKeyFile.h>

static std::string tempPath(const char* name)
{
  return std::string(name) + "-" + std::to_string((long)time(nullptr)) +
         ".pem";
}

static std::string readFile(const std::string& path)
{
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

// What SSecurityRSAAES does with it: PEM to DER to a key pair
static bool parses(const std::string& pem, unsigned* bits)
{
  const std::string begin = "-----BEGIN RSA PRIVATE KEY-----\n";
  const std::string end = "-----END RSA PRIVATE KEY-----";
  size_t b = pem.find(begin), e = pem.find(end);
  if (b != 0 || e == std::string::npos)
    return false;
  std::string b64;
  for (size_t i = begin.size(); i < e; i++) {
    if (pem[i] != '\n')
      b64 += pem[i];
  }
  std::vector<uint8_t> der(BASE64_DECODE_LENGTH(b64.size()));
  struct base64_decode_ctx ctx;
  size_t len = der.size();
  base64_decode_init(&ctx);
  if (!base64_decode_update(&ctx, &len, der.data(), b64.size(),
                            b64.data()) || !base64_decode_final(&ctx))
    return false;

  struct rsa_public_key pub;
  struct rsa_private_key key;
  rsa_public_key_init(&pub);
  rsa_private_key_init(&key);
  bool ok = rsa_keypair_from_der(&pub, &key, 0, len, der.data());
  *bits = ok ? key.size * 8 : 0;
  rsa_public_key_clear(&pub);
  rsa_private_key_clear(&key);
  return ok;
}

TEST(RSAKeyFile, makesAKeyTheServerCanRead)
{
  std::string path = tempPath("rsakeyfile-test");
  remove(path.c_str());
  rfb::generateRSAKeyFile(path.c_str(), 1024);

  std::string pem = readFile(path);
  unsigned bits;
  EXPECT_TRUE(parses(pem, &bits)) << pem;
  EXPECT_EQ(bits, 1024u);
  // PEM lines of at most 64
  std::istringstream lines(pem);
  for (std::string line; std::getline(lines, line); )
    EXPECT_LE(line.size(), 64u);
  remove(path.c_str());
}

TEST(RSAKeyFile, neverOverwrites)
{
  std::string path = tempPath("rsakeyfile-exists");
  {
    std::ofstream f(path);
    f << "someone else's";
  }
  EXPECT_ANY_THROW(rfb::generateRSAKeyFile(path.c_str(), 1024));
  EXPECT_EQ(readFile(path), "someone else's");
  remove(path.c_str());
}

TEST(RSAKeyFile, eachKeyIsNew)
{
  std::string a = tempPath("rsakeyfile-a"), b = tempPath("rsakeyfile-b");
  remove(a.c_str());
  remove(b.c_str());
  rfb::generateRSAKeyFile(a.c_str(), 1024);
  rfb::generateRSAKeyFile(b.c_str(), 1024);
  EXPECT_NE(readFile(a), readFile(b));
  remove(a.c_str());
  remove(b.c_str());
}
