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

// -=- RSAKeyFile.h
//
// The server's RSA key for the RSA-AES security types, made by the server
// itself when there is none, so that a fresh install can offer RA2 without
// anyone running a key tool first (D59). Written as a PKCS#1 PEM file,
// which SSecurityRSAAES reads.

#ifndef __RFB_RSAKEYFILE_H__
#define __RFB_RSAKEYFILE_H__

#include <string>

namespace rfb {

  // Makes a new key of the given size and writes it to path, which must
  // not exist yet (on Unix it is made readable by its owner only; on
  // Windows it takes the folder's permissions). Throws on failure.
  void generateRSAKeyFile(const char* path, unsigned bits);

}

#endif
