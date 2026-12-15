/* Copyright (C) 2002-2003 RealVNC Ltd.  All Rights Reserved.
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


#ifndef __RFB_LISTCONNINFO_INCLUDED__
#define __RFB_LISTCONNINFO_INCLUDED__

#include <stdint.h>
#include <time.h>

#include <list>
#include <string>

namespace winvnc {

  struct ListConnInfo  {
    ListConnInfo() : disableClients(false) {}

    void Clear() {
      conn.clear();
      IP_address.clear();
      status.clear();
      names.clear();
      sinces.clear();
    }

    bool Empty() { return conn.empty();}

    void iBegin() {
      ci = conn.begin();
      Ii = IP_address.begin();
      si = status.begin();
      ni = names.begin();
      ti = sinces.begin();
    }

    bool iEnd() { return ci == conn.end();}

    void iNext() {
      ci++;
      Ii++;
      si++;
      ni++;
      ti++;
    }

    // Conn is the connection's SConnection::getId(); Name is as shown
    // (with "(unverified)"), empty if there is none; Since is when it
    // connected (time(), 0 if not known)
    void addInfo(uint64_t Conn, const char* IP, int Status,
                 const char* Name = "", uint64_t Since = 0) {
      conn.push_back(Conn);
      IP_address.push_back(IP);
      status.push_back(Status);
      names.push_back(Name);
      sinces.push_back(Since);
    }

    // The columns of the connections list: name, address, when it
    // connected, status
    void iGetCharInfo(const char* buf[4]) {
      buf[0] = ni->empty() ? "(no name)" : ni->c_str();
      buf[1] = Ii->c_str();
      sinceText.clear();
      if (*ti) {
        time_t t = (time_t)*ti;
        struct tm* lt = localtime(&t);
        char text[16];
        if (lt && strftime(text, sizeof(text), "%H:%M", lt))
          sinceText = text;
      }
      buf[2] = sinceText.c_str();
      switch (*si) {
      case 0:
        buf[3] = "Full control";
        break;
      case 1:
        buf[3] = "View only";
        break;
      case 2:
        buf[3] = "Stop updating";
        break;
      default:
        buf[3] = "Logging in";
      }
    }

    const std::string& iGetAddress() { return *Ii;}

    const std::string& iGetName() { return *ni;}

    uint64_t iGetSince() { return *ti;}

    uint64_t iGetConn() { return *ci;}

    int iGetStatus() { return *si;}

    void iSetStatus(int istatus) { *si = istatus;}

    void Copy(ListConnInfo* InputList) {
      Clear();
      if (InputList->Empty()) return;
      for (InputList->iBegin(); !InputList->iEnd(); InputList->iNext()) {
        iAdd(InputList);
      }
      setDisable(InputList->getDisable());
    }

    void iAdd (ListConnInfo* InputList) {
      addInfo(InputList->iGetConn(), InputList->iGetAddress().c_str(),
              InputList->iGetStatus(), InputList->iGetName().c_str(),
              InputList->iGetSince());
    }

    void setDisable(bool disable) {disableClients = disable;}

    bool getDisable() {return disableClients;}

    void setAllStatus(int stat) {
      std::list<int>::iterator st;
      for (st = status.begin(); st != status.end(); st++)
        *st = stat;
    }

  private:
    std::list<uint64_t> conn;
    std::list<std::string> IP_address;
    std::list<int> status;
    std::list<std::string> names;
    std::list<uint64_t> sinces;
    std::list<uint64_t>::iterator ci;
    std::list<std::string>::iterator Ii;
    std::list<int>::iterator si;
    std::list<std::string>::iterator ni;
    std::list<uint64_t>::iterator ti;
    std::string sinceText;
    bool disableClients;
  };
};
#endif

