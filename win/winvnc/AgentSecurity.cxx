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

#include <winvnc/AgentSecurity.h>

#include <sddl.h>
#include <stdint.h>
#include <stdio.h>

#include <stdexcept>
#include <vector>

#include <core/Exception.h>
#include <core/i18n.h>

using namespace winvnc;

// What the user (and the owner, whoever that is) may do to the agent's
// process and threads: PROCESS_QUERY_LIMITED_INFORMATION and SYNCHRONIZE,
// the same bits for threads. And to its token: TOKEN_QUERY. SYSTEM may
// do anything.
enum class Object { Process, Token };

static std::string sidOf(HANDLE token)
{
  std::vector<uint8_t> info;
  DWORD len = 0;
  char* str;
  std::string result;

  GetTokenInformation(token, TokenUser, nullptr, 0, &len);
  if (len == 0)
    return {};
  info.resize(len);
  if (!GetTokenInformation(token, TokenUser, info.data(), len, &len))
    return {};
  if (!ConvertSidToStringSidA(((TOKEN_USER*)info.data())->User.Sid, &str))
    return {};
  result = str;
  LocalFree(str);
  return result;
}

static PSECURITY_DESCRIPTOR descriptorFor(Object object,
                                          const std::string& sid)
{
  char sddl[256];
  PSECURITY_DESCRIPTOR sd;

  if (object == Object::Process)
    snprintf(sddl, sizeof(sddl),
             "D:P(A;;GA;;;SY)(A;;0x101000;;;%s)(A;;0x101000;;;OW)",
             sid.c_str());
  else
    snprintf(sddl, sizeof(sddl), "D:P(A;;GA;;;SY)(A;;0x8;;;%s)(A;;0x8;;;OW)",
             sid.c_str());
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(
        sddl, SDDL_REVISION_1, &sd, nullptr))
    throw core::win32_error(_("Unable to build the agent's security"),
                            GetLastError());
  return sd;
}

AgentSecurity::AgentSecurity()
  : agentToken(nullptr), descriptor(nullptr), attributes()
{
}

AgentSecurity::~AgentSecurity()
{
  if (agentToken)
    CloseHandle(agentToken);
  if (descriptor)
    LocalFree(descriptor);
}

void AgentSecurity::prepare(HANDLE userToken)
{
  PSID high;
  TOKEN_MANDATORY_LABEL label = {};
  TOKEN_DEFAULT_DACL defaultDacl;
  BOOL present, defaulted;
  PACL dacl;

  userSid = sidOf(userToken);
  if (userSid.empty())
    throw core::win32_error(_("Unable to find the signed-in user"),
                            GetLastError());

  if (!DuplicateTokenEx(userToken, MAXIMUM_ALLOWED, nullptr,
                        SecurityImpersonation, TokenPrimary, &agentToken))
    throw core::win32_error(_("Unable to copy the user's token"),
                            GetLastError());

  // High, so the user's ordinary programs can't send its windows input
  if (!ConvertStringSidToSidA("S-1-16-12288", &high))
    throw core::win32_error("ConvertStringSidToSid", GetLastError());
  label.Label.Attributes = SE_GROUP_INTEGRITY;
  label.Label.Sid = high;
  BOOL ok = SetTokenInformation(agentToken, TokenIntegrityLevel, &label,
                                sizeof(label) + GetLengthSid(high));
  DWORD err = GetLastError();
  LocalFree(high);
  if (!ok)
    throw core::win32_error(_("Unable to raise the agent's integrity"), err);

  // Its process and threads, and whatever it creates without security
  // of its own (more threads, events), closed to the user
  descriptor = descriptorFor(Object::Process, userSid);
  attributes.nLength = sizeof(attributes);
  attributes.lpSecurityDescriptor = descriptor;
  attributes.bInheritHandle = FALSE;
  if (!GetSecurityDescriptorDacl(descriptor, &present, &dacl, &defaulted) ||
      !present)
    throw core::win32_error("GetSecurityDescriptorDacl", GetLastError());
  defaultDacl.DefaultDacl = dacl;
  if (!SetTokenInformation(agentToken, TokenDefaultDacl, &defaultDacl,
                           sizeof(defaultDacl)))
    throw core::win32_error(_("Unable to set the agent's default security"),
                            GetLastError());
}

void AgentSecurity::finish(HANDLE process)
{
  HANDLE token;
  PSECURITY_DESCRIPTOR sd = descriptorFor(Object::Token, userSid);

  if (!OpenProcessToken(process, WRITE_DAC, &token)) {
    DWORD err = GetLastError();
    LocalFree(sd);
    throw core::win32_error(_("Unable to open the agent's token"), err);
  }
  BOOL ok = SetKernelObjectSecurity(token, DACL_SECURITY_INFORMATION, sd);
  DWORD err = GetLastError();
  CloseHandle(token);
  LocalFree(sd);
  if (!ok)
    throw core::win32_error(_("Unable to set the agent's token security"),
                            err);
}
