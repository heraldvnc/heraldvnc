/* 
 * Copyright (C) 2006 Martin Koegler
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

#include <assert.h>
#include <string.h>
#include <security/pam_appl.h>
#include <grp.h>
#include <pwd.h>

#include <string>
#include <vector>

#include <core/Configuration.h>
#include <core/LogWriter.h>
#include <core/i18n.h>

#include <rfb/UnixPasswordValidator.h>

using namespace rfb;

static core::LogWriter vlog("UnixPasswordValidator");

static core::StringParameter
  pamService("PAMService",
             _("Service name for PAM password validation"),
             "heraldvnc");
core::AliasParameter
  pam_service("pam_service", &pamService);

std::string UnixPasswordValidator::displayName;

typedef struct
{
  const char *username;
  const char *password;
  std::string &msg;
} AuthData;

#if defined(__sun)
static int pam_callback(int count, struct pam_message **in,
                        struct pam_response **out, void *ptr)
#else
static int pam_callback(int count, const struct pam_message **in,
                        struct pam_response **out, void *ptr)
#endif
{
  int i;
  AuthData *auth = (AuthData *) ptr;
  struct pam_response *resp =
    (struct pam_response *) malloc (sizeof (struct pam_response) * count);

  if (!resp && count)
    return PAM_CONV_ERR;

  for (i = 0; i < count; i++) {
    resp[i].resp_retcode = PAM_SUCCESS;
    switch (in[i]->msg_style) {
    // For the log, not the client: before it has logged in, it mustn't
    // learn that an account is locked or its password has expired
    case PAM_TEXT_INFO:
      vlog.info(_("PAM: %s"), in[i]->msg);
      resp[i].resp = nullptr;
      break;
    case PAM_ERROR_MSG:
      vlog.error(_("PAM: %s"), in[i]->msg);
      resp[i].resp = nullptr;
      break;
    case PAM_PROMPT_ECHO_ON:	/* Send Username */
      resp[i].resp = strdup(auth->username);
      break;
    case PAM_PROMPT_ECHO_OFF:	/* Send Password */
      resp[i].resp = strdup(auth->password);
      break;
    default:
      free(resp);
      return PAM_CONV_ERR;
    }
  }

  *out = resp;
  return PAM_SUCCESS;
}

// Whether the user is in one of the groups, its primary group included
static bool inGroups(const char* username,
                     const std::vector<std::string>& groups)
{
  struct passwd* pw;
  std::vector<gid_t> gids(64);
  int n;

  if (groups.empty())
    return false;
  pw = getpwnam(username);
  if (!pw)
    return false;
  n = gids.size();
  if (getgrouplist(username, pw->pw_gid, gids.data(), &n) < 0) {
    gids.resize(n);
    if (getgrouplist(username, pw->pw_gid, gids.data(), &n) < 0)
      return false;
  }
  gids.resize(n);
  for (const std::string& name : groups) {
    struct group* gr = getgrnam(name.c_str());
    if (!gr)
      continue;
    for (gid_t g : gids) {
      if (g == gr->gr_gid)
        return true;
    }
  }
  return false;
}

bool UnixPasswordValidator::validateInternal(SConnection * /* sc */,
					     const char *username,
					     const char *password,
					     std::string &msg)
{
  int ret;
  AuthData auth = { username, password, msg };
  struct pam_conv conv = {
    pam_callback,
    &auth
  };
  pam_handle_t *pamh = nullptr;
  ret = pam_start(pamService, username, &conv, &pamh);
  if (ret != PAM_SUCCESS) {
    /* Can't call pam_strerror() here because the content of pamh undefined */
    vlog.error(_("Failed to initialized PAM: %d"), ret);
    return false;
  }
#ifdef PAM_XDISPLAY
  /* displayName set set for X but not Wayland sessions */
  if (displayName.length() > 0) {
    /* Pass the display name to PAM modules but PAM_XDISPLAY may not be
    * recognized by modules built with old versions of PAM */
    ret = pam_set_item(pamh, PAM_XDISPLAY, displayName.c_str());
    if (ret != PAM_SUCCESS && ret != PAM_BAD_ITEM) {
      vlog.error(_("Failed to set PAM_XDISPLAY: %s (%d)"),
                pam_strerror(pamh, ret), ret);
      goto error;
    }
  }
#endif
  ret = pam_authenticate(pamh, 0);
  if (ret != PAM_SUCCESS) {
    vlog.error(_("PAM authentication failed: %s (%d)"),
               pam_strerror(pamh, ret), ret);
    goto error;
  }
  ret = pam_acct_mgmt(pamh, 0);
  if (ret != PAM_SUCCESS) {
    vlog.error(_("PAM authorization failed: %s (%d)"),
               pam_strerror(pamh, ret), ret);
    goto error;
  }
  pam_end(pamh, PAM_SUCCESS);
  // Listed by name, or in one of the listed groups
  if (!listedByName(username) && !inGroups(username, listedGroups())) {
    vlog.info("%s logged in correctly but isn't allowed (PlainUsers)",
              username);
    return false;
  }
  return true;
error:
  pam_end(pamh, ret);
  return false;
}
