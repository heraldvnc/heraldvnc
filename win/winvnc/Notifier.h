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

// -=- Notifier.h
//
// The connection notifications on the local desktop (HV-NOT-1, 2, 6, 7):
// a toast when someone connects, and a banner across the top of every
// monitor for as long as anyone is connected. Both are HeraldVNC's own
// windows rather than Windows notifications, so the user's notification
// settings and "Do not disturb" can't hide them (D20, D37). Both offer
// Disconnect.
//
// The windows live on the notifier's own thread; update() can be called
// from any thread.

#ifndef __WINVNC_NOTIFIER_H__
#define __WINVNC_NOTIFIER_H__

#include <winsock2.h>
#include <windows.h>

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <winvnc/Notification.h>

namespace winvnc {

  class Notifier {
  public:
    class Handler {
    public:
      virtual ~Handler() {}
      // On the notifier's thread
      virtual void disconnectSession(uint64_t id) = 0;
      virtual void disconnectAllSessions() = 0;
      // Another program's window has kept the banner covered for a few
      // seconds (by: that program's file name), or the banner can be
      // seen again
      virtual void bannerCovered(const std::string& /*by*/,
                                 bool /*covered*/) {}
    };

    enum class BannerSize { Small, Medium, Large };

    // "Small", "Medium" or "Large", any case; false if it's none of them
    static bool parseBannerSize(const std::string& name, BannerSize* size) {
      static const char* names[] = {"Small", "Medium", "Large"};
      for (int i = 0; i < 3; i++) {
        if (_stricmp(name.c_str(), names[i]) == 0) {
          *size = (BannerSize)i;
          return true;
        }
      }
      return false;
    }

    struct Settings {
      int toastSeconds = 5;      // 3-10, or 0 for no toast
      bool banner = true;
      BannerSize bannerSize = BannerSize::Medium;
      bool indicatorOff = false; // by policy (D20): no toast, no banner
    };

    explicit Notifier(Handler* handler);
    ~Notifier();

    void update(const std::vector<Session>& sessions);
    void setSettings(const Settings& settings);

    // The notifier's thread still answers (any thread)
    bool responsive();

    // Everything the notifier's thread and window procedures share
    struct Impl;

  private:
    void threadMain();

    Impl* impl;
    std::thread thread;
  };

};

#endif
