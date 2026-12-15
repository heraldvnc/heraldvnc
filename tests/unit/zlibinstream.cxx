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

#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <rdr/BufferedInStream.h>
#include <rdr/MemInStream.h>
#include <rdr/MemOutStream.h>
#include <rdr/ZlibInStream.h>
#include <rdr/ZlibOutStream.h>

// What a peer sends: the data through a ZlibOutStream, flushed after
// each piece
static std::vector<uint8_t> deflated(const std::vector<std::string>& pieces)
{
  rdr::MemOutStream mos;
  rdr::ZlibOutStream zos(&mos);
  for (const std::string& s : pieces) {
    zos.writeBytes((const uint8_t*)s.data(), s.size());
    zos.flush();
  }
  return std::vector<uint8_t>(mos.data(), mos.data() + mos.length());
}

// Hands out what it holds one byte at a time, so that each byte of a
// compressed stream reaches ZlibInStream in a call of its own
class OneByteStream : public rdr::BufferedInStream {
public:
  OneByteStream(const std::vector<uint8_t>& d) : data(d), pos(0) {}
private:
  bool fillBuffer() override {
    if (pos == data.size())
      return false;
    *(uint8_t*)end++ = data[pos++];
    return true;
  }
  std::vector<uint8_t> data;
  size_t pos;
};

TEST(ZlibInStream, flushedDataIsRead)
{
  std::vector<uint8_t> z = deflated({"hello, world"});
  rdr::MemInStream mis(z.data(), z.size());
  rdr::ZlibInStream zis;
  char out[12];

  zis.setUnderlying(&mis, z.size());
  ASSERT_TRUE(zis.hasData(sizeof(out)));
  zis.readBytes((uint8_t*)out, sizeof(out));
  EXPECT_EQ(std::string(out, sizeof(out)), "hello, world");
  zis.flushUnderlying();
  EXPECT_EQ(mis.avail(), 0u);
}

TEST(ZlibInStream, presetDictionaryIsRefused)
{
  // A valid header with the preset dictionary flag, the dictionary's
  // checksum, then data that can't be read without it
  const std::vector<uint8_t> z = {0x78, 0x20, 0, 0, 0, 1,
                                  'x', 'x', 'x', 'x', 'x'};
  rdr::MemInStream mis(z.data(), z.size());
  rdr::ZlibInStream zis;

  zis.setUnderlying(&mis, z.size());
  EXPECT_THROW(zis.hasData(1), std::runtime_error);
}

TEST(ZlibInStream, readingPastTheEndIsRefused)
{
  // An ended stream holding nothing (zlib's own compress() of ""), then
  // bytes the stream will never take
  const std::vector<uint8_t> z = {0x78, 0x9c, 0x03, 0x00, 0, 0, 0, 1,
                                  'x', 'y', 'z'};
  rdr::MemInStream mis(z.data(), z.size());
  rdr::ZlibInStream zis;

  zis.setUnderlying(&mis, z.size());
  EXPECT_THROW(zis.hasData(1), std::runtime_error);
}

TEST(ZlibInStream, flushingPastTheEndIsRefused)
{
  // The same leftovers, found only when the reader flushes
  std::vector<uint8_t> z = {0x78, 0x9c, 0x4b, 0x04, 0x00,
                            0x00, 0x62, 0x00, 0x62, 'x', 'y', 'z'};
  rdr::MemInStream mis(z.data(), z.size());
  rdr::ZlibInStream zis;

  zis.setUnderlying(&mis, z.size());
  ASSERT_TRUE(zis.hasData(1));
  EXPECT_EQ(zis.readU8(), 'a');
  EXPECT_THROW(zis.flushUnderlying(), std::runtime_error);
}

TEST(ZlibInStream, bytesThatGiveNoDataAreTaken)
{
  // Between the two pieces is the flush's empty block: four bytes that
  // give no data, each in a call of its own here
  std::vector<uint8_t> z = deflated({"hello, ", "world"});
  OneByteStream obs(z);
  rdr::ZlibInStream zis;
  char out[12];

  zis.setUnderlying(&obs, z.size());
  ASSERT_TRUE(zis.hasData(sizeof(out)));
  zis.readBytes((uint8_t*)out, sizeof(out));
  EXPECT_EQ(std::string(out, sizeof(out)), "hello, world");
}
