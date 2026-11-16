// ControlPanel.h: interface for the ControlPanel class.
//
//////////////////////////////////////////////////////////////////////

#ifndef AFX_CONTROLPANEL_H__
#define AFX_CONTROLPANEL_H__


#pragma once


#include <list>
#include <rfb_win32/Dialog.h>
#include <rfb_win32/ListViewControl.h>
#include <rfb_win32/Win32Util.h>

#include "resource.h"
#include "ListConnInfo.h"

namespace winvnc {

  // From the Control Panel to the tray icon's window
  const UINT WM_CPANEL_COMMAND = WM_USER + 2;

  class ControlPanel : rfb::win32::Dialog, rfb::win32::ListViewControl {
  public:
    enum Command { DisconnectAll = 2, SetStatus = 3, Refresh = 4 };

    ControlPanel(HWND hSTIcon) : Dialog(GetModuleHandle(nullptr)), ListViewControl(){
      m_hSTIcon = hSTIcon;
      stop_updating = false;
      newDisabled = false;
    };
    virtual bool showDialog();
    void initDialog() override;
    bool onCommand(int item, int cmd) override;
    void UpdateListView(ListConnInfo* LCInfo);
    HWND GetHandle() {return handle;};
    void SendCommand(DWORD command, int data);
    ~ControlPanel();
    ListConnInfo ListConnStatus;
  protected: 
    BOOL dialogProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) override;
    void getSelConnInfo();
    HWND m_hSTIcon;
    ListConnInfo ListConn;
    ListConnInfo ListSelConn;
    bool stop_updating;
    // Refusing new connections, as the server last said (the tray's
    // Control Session Access menu changes it)
    bool newDisabled;
  };
};

#endif  
