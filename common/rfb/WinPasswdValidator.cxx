/* Copyright (C) 2005-2006 Martin Koegler
 * Copyright (C) 2006 OCCAM Financial Technology
 * Copyright (C) 2010 TigerVNC Team
 * Copyright 2026 Mike Brady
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

#include <windows.h>
#include <sddl.h>

#include <vector>

#include <core/LogWriter.h>
#include <core/string.h>

#include <rfb/WinPasswdValidator.h>

using namespace rfb;

static core::LogWriter vlog("WinPasswdValidator");

// Whether the logged-on account is in one of the groups. A local
// administrator's network logon is filtered, Administrators only being
// there to deny, but the account is still a member: so every group in
// the token counts, whatever its attributes.
static bool inGroups(HANDLE token, const std::vector<std::string>& groups)
{
	DWORD len = 0;
	std::vector<uint8_t> buf;

	GetTokenInformation(token, TokenGroups, nullptr, 0, &len);
	if (len == 0)
		return false;
	buf.resize(len);
	if (!GetTokenInformation(token, TokenGroups, buf.data(), len, &len))
		return false;
	TOKEN_GROUPS* tg = (TOKEN_GROUPS*)buf.data();

	for (const std::string& group : groups) {
		PSID sid = nullptr;
		std::vector<uint8_t> named;

		if (group.compare(0, 2, "S-") == 0) {
			if (!ConvertStringSidToSidA(group.c_str(), &sid))
				continue;
		} else {
			DWORD sidLen = 0, domLen = 0;
			SID_NAME_USE use;
			std::wstring name = core::utf8ToUTF16(group.c_str());
			LookupAccountNameW(nullptr, name.c_str(), nullptr, &sidLen,
			                   nullptr, &domLen, &use);
			if (sidLen == 0) {
				vlog.debug("No such group: %s", group.c_str());
				continue;
			}
			named.resize(sidLen);
			std::vector<wchar_t> dom(domLen + 1);
			if (!LookupAccountNameW(nullptr, name.c_str(), named.data(),
			                        &sidLen, dom.data(), &domLen, &use))
				continue;
		}

		PSID want = sid ? sid : (PSID)named.data();
		bool found = false;
		for (DWORD i = 0; i < tg->GroupCount; i++) {
			if (EqualSid(tg->Groups[i].Sid, want)) {
				found = true;
				break;
			}
		}
		if (sid)
			LocalFree(sid);
		if (found)
			return true;
	}
	return false;
}

bool WinPasswdValidator::validateInternal(rfb::SConnection* /*sc*/,
					  const char* username,
					  const char* password,
					  std::string & /* msg */)
{
	HANDLE handle;

	// What came over the wire is UTF-8; the A version would read it in
	// the local code page, and non-ASCII names and passwords would fail
	std::wstring user = core::utf8ToUTF16(username);
	std::wstring pass = core::utf8ToUTF16(password);
	BOOL ret = LogonUserW(user.c_str(), L".", pass.c_str(),
			      LOGON32_LOGON_NETWORK,
			      LOGON32_PROVIDER_DEFAULT, &handle);
	SecureZeroMemory(&pass[0], pass.size() * sizeof(wchar_t));
	if (ret == 0)
		return false;

	// Listed by name, or in one of the listed groups
	bool ok = listedByName(username) || inGroups(handle, listedGroups());
	CloseHandle(handle);
	if (!ok)
		vlog.info("%s logged in correctly but isn't allowed (PlainUsers)",
		          username);
	return ok;
}
