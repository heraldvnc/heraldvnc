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

// -=- AgentSecurity.h
//
// How the service's server starts the agent (D46): as the signed-in user,
// but out of reach of the user's other programs. They may only see that
// it runs and wait for it to end: no reading or writing its memory, no
// new threads in it, no killing or suspending it, no taking its handles,
// and no changing that, since OWNER RIGHTS keeps the owner to the same.
// Its integrity is High, so window messages and input from the user's
// ordinary (medium) programs don't reach its windows. It is still the
// user, not an administrator.

#ifndef __WINVNC_AGENT_SECURITY_H__
#define __WINVNC_AGENT_SECURITY_H__

#include <winsock2.h>
#include <windows.h>

#include <string>

namespace winvnc {

  class AgentSecurity {
  public:
    AgentSecurity();
    ~AgentSecurity();

    // From the signed-in user's token: the agent's token, and the
    // security for its process and thread. Throws with a reason.
    void prepare(HANDLE userToken);

    HANDLE token() const { return agentToken; }
    SECURITY_ATTRIBUTES* processSecurity() { return &attributes; }

    // Once the agent's process exists (suspended): lets the agent query
    // its own token, which got our default DACL too. Throws.
    void finish(HANDLE process);

  private:
    HANDLE agentToken;
    PSECURITY_DESCRIPTOR descriptor;
    SECURITY_ATTRIBUTES attributes;
    std::string userSid;
  };

}

#endif
