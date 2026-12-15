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

#include <gtest/gtest.h>

#include <windows.h>
#include <sddl.h>

#include <winvnc/InstallCheck.h>

using namespace winvnc::install;

static const char* TI =
  "S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464";

// Whether the descriptor in SDDL passes, and who it names if not
static bool passes(const std::string& sddl, Kind kind,
                   std::string* who = nullptr)
{
  PSECURITY_DESCRIPTOR sd;
  std::string w;
  bool result;

  if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
        sddl.c_str(), SDDL_REVISION_1, &sd, nullptr))
    throw std::runtime_error("bad SDDL in the test: " + sddl);
  result = onlyAdminsCanChange(sd, kind, &w);
  LocalFree(sd);
  if (who)
    *who = w;
  return result;
}

// C:\ on Windows 11: anyone may make folders in it, and gets Modify on
// what they make (inherit only)
static const std::string driveRoot = std::string("O:") + TI +
  "D:PAI(A;OICI;FA;;;BA)(A;OICI;FA;;;SY)(A;OICI;0x1200a9;;;BU)"
  "(A;OICIIO;SDGXGWGR;;;AU)(A;;LC;;;AU)";

// C:\Program Files\HeraldVNC, made by an elevated administrator
static const std::string programFiles = std::string("O:BA") +
  "D:AI(A;ID;FA;;;" + TI + ")(A;OICIIOID;GA;;;" + TI + ")"
  "(A;ID;0x1301bf;;;SY)(A;OICIIOID;GA;;;SY)"
  "(A;ID;0x1301bf;;;BA)(A;OICIIOID;GA;;;BA)"
  "(A;ID;0x1200a9;;;BU)(A;OICIIOID;GXGR;;;BU)(A;OICIIOID;GA;;;CO)"
  "(A;ID;0x1200a9;;;AC)(A;OICIIOID;GXGR;;;AC)";

// A folder made under C:\ by an administrator: Authenticated Users may
// modify it, as C:\ passes on
static const std::string underRoot = std::string("O:BA") +
  "D:AI(A;OICIID;FA;;;BA)(A;OICIID;FA;;;SY)(A;OICIID;0x1200a9;;;BU)"
  "(A;ID;0x1301bf;;;AU)(A;OICIIOID;SDGXGWGR;;;AU)";

TEST(InstallCheck, driveRootIsFineAbove)
{
  EXPECT_TRUE(passes(driveRoot, Kind::Ancestor));
}

TEST(InstallCheck, driveRootIsNoPlaceForTheProgram)
{
  // Anyone may add to it, so a DLL could be put next to the server
  std::string who;
  EXPECT_FALSE(passes(driveRoot, Kind::Folder, &who));
  EXPECT_EQ(who, "S-1-5-11");
}

TEST(InstallCheck, programFilesPasses)
{
  EXPECT_TRUE(passes(programFiles, Kind::Folder));
  EXPECT_TRUE(passes(programFiles, Kind::File));
  EXPECT_TRUE(passes(programFiles, Kind::Ancestor));
}

TEST(InstallCheck, folderUnderRootFails)
{
  std::string who;
  EXPECT_FALSE(passes(underRoot, Kind::Folder, &who));
  EXPECT_EQ(who, "S-1-5-11");
  EXPECT_FALSE(passes(underRoot, Kind::File));
  // Modify includes DELETE: it could be renamed away and replaced
  EXPECT_FALSE(passes(underRoot, Kind::Ancestor));
}

TEST(InstallCheck, ownerMustBeAnAdministrator)
{
  std::string who;
  // A user's own folder, with otherwise perfect permissions
  EXPECT_FALSE(passes("O:S-1-5-21-1-2-3-1001D:P(A;;FA;;;SY)(A;;FA;;;BA)",
                      Kind::Folder, &who));
  EXPECT_EQ(who, "S-1-5-21-1-2-3-1001 (the owner)");
  EXPECT_TRUE(passes("O:SYD:P(A;;FA;;;SY)(A;;FA;;;BA)", Kind::Folder));
  EXPECT_TRUE(passes(std::string("O:") + TI + "D:P(A;;FA;;;SY)",
                     Kind::File));
}

TEST(InstallCheck, noDaclMeansEveryone)
{
  // Built by hand: not every SDDL parser turns NO_ACCESS_CONTROL into a
  // null DACL
  SECURITY_DESCRIPTOR sd;
  PSID admins;
  std::string who;

  ASSERT_TRUE(ConvertStringSidToSidA("S-1-5-32-544", &admins));
  ASSERT_TRUE(InitializeSecurityDescriptor(&sd,
                                           SECURITY_DESCRIPTOR_REVISION));
  ASSERT_TRUE(SetSecurityDescriptorOwner(&sd, admins, FALSE));
  ASSERT_TRUE(SetSecurityDescriptorDacl(&sd, TRUE, nullptr, FALSE));
  EXPECT_FALSE(onlyAdminsCanChange(&sd, Kind::File, &who));
  EXPECT_EQ(who, "everyone (no permissions set)");
  LocalFree(admins);
}

TEST(InstallCheck, readingIsFine)
{
  EXPECT_TRUE(passes("O:BAD:P(A;;FA;;;SY)(A;;FR;;;WD)(A;;FX;;;BU)",
                     Kind::Folder));
}

TEST(InstallCheck, eachWayToChangeIsCaught)
{
  // Add a file, add a folder, remove or rename something in it, remove or
  // rename it, its permissions, its owner, generic write and all
  const char* folderRights[] = {"0x2", "0x4", "0x40", "SD", "WD", "WO",
                                "GW", "GA"};
  for (const char* r : folderRights)
    EXPECT_FALSE(passes(std::string("O:BAD:P(A;;FA;;;SY)(A;;") + r +
                        ";;;BU)", Kind::Folder)) << r;

  const char* fileRights[] = {"0x2", "0x4", "SD", "WD", "WO", "GW", "GA"};
  for (const char* r : fileRights)
    EXPECT_FALSE(passes(std::string("O:BAD:P(A;;FA;;;SY)(A;;") + r +
                        ";;;BU)", Kind::File)) << r;

  const char* ancestorRights[] = {"0x40", "SD", "WD", "WO", "GA"};
  for (const char* r : ancestorRights)
    EXPECT_FALSE(passes(std::string("O:BAD:P(A;;FA;;;SY)(A;;") + r +
                        ";;;BU)", Kind::Ancestor)) << r;
  // Adding files and folders above is fine
  EXPECT_TRUE(passes("O:BAD:P(A;;FA;;;SY)(A;;0x6;;;BU)", Kind::Ancestor));
  EXPECT_TRUE(passes("O:BAD:P(A;;FA;;;SY)(A;;GW;;;BU)", Kind::Ancestor));
}

TEST(InstallCheck, inheritOnlyEntriesDontCount)
{
  EXPECT_TRUE(passes("O:BAD:P(A;;FA;;;SY)(A;OICIIO;GA;;;BU)",
                     Kind::Folder));
}

TEST(InstallCheck, denyingEntriesDontHelp)
{
  // Deny first, then allow: Windows would deny, but we don't count on it
  EXPECT_FALSE(passes("O:BAD:P(D;;FA;;;BU)(A;;FA;;;BU)", Kind::File));
  EXPECT_TRUE(passes("O:BAD:P(D;;FA;;;BU)(A;;FA;;;SY)", Kind::File));
}
