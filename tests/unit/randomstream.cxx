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

#include <algorithm>
#include <vector>

#include <gtest/gtest.h>

#include <rdr/RandomStream.h>

TEST(RandomStream, givesData)
{
  rdr::RandomStream rs;
  uint8_t a[64], b[64], zero[64] = {};

  ASSERT_TRUE(rs.hasData(sizeof(a)));
  rs.readBytes(a, sizeof(a));
  ASSERT_TRUE(rs.hasData(sizeof(b)));
  rs.readBytes(b, sizeof(b));
  EXPECT_NE(memcmp(a, zero, sizeof(a)), 0);
  EXPECT_NE(memcmp(a, b, sizeof(a)), 0);
}

TEST(RandomStream, twoStreamsDiffer)
{
  // The old fallback seeded from the time and the process id, so two
  // streams made at once gave the same bytes
  rdr::RandomStream rs1, rs2;
  uint8_t a[32], b[32];

  ASSERT_TRUE(rs1.hasData(sizeof(a)));
  rs1.readBytes(a, sizeof(a));
  ASSERT_TRUE(rs2.hasData(sizeof(b)));
  rs2.readBytes(b, sizeof(b));
  EXPECT_NE(memcmp(a, b, sizeof(a)), 0);
}

TEST(RandomStream, moreThanOneBuffer)
{
  rdr::RandomStream rs;
  std::vector<uint8_t> big(100000);

  // In pieces, as streams are read: each must be asked for first
  for (size_t i = 0; i < big.size(); i += 1000) {
    ASSERT_TRUE(rs.hasData(1000));
    rs.readBytes(&big[i], 1000);
  }
  // Not all one value
  EXPECT_NE(std::count(big.begin(), big.end(), big[0]), (long)big.size());
}
