/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
 * Copyright 2011-2019 Pierre Ossman for Cendio AB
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

// -=- SDisplay.h
//
// The SDisplay class encapsulates a system display.

#ifndef __RFB_SDISPLAY_H__
#define __RFB_SDISPLAY_H__

#include <core/Configuration.h>

#include <rfb/SDesktop.h>
#include <rfb/UpdateTracker.h>

#include <rfb_win32/Handle.h>
#include <rfb_win32/EventManager.h>
#include <rfb_win32/SInput.h>
#include <rfb_win32/Clipboard.h>
#include <rfb_win32/CleanDesktop.h>
#include <rfb_win32/WMCursor.h>
#include <rfb_win32/WMNotifier.h>
#include <rfb_win32/DeviceFrameBuffer.h>
#include <rfb_win32/DeviceContext.h>

namespace rfb {

  namespace win32 {

    //
    // -=- SDisplay
    //

    class SDisplayCore {
    public:
      virtual ~SDisplayCore() {};
      virtual void setScreenRect(const core::Rect& screenRect_) = 0;
      virtual void flushUpdates() = 0;
      // True if the core writes the pixels into the pixel buffer itself,
      // so that grabbing with GDI is not needed
      virtual bool providesPixels() const { return false; }
      // True if the core tracks the cursor itself, so that SDisplay gets
      // it from flushCursor() rather than asking the window manager
      virtual bool providesCursor() const { return false; }
      // Passes the cursor's changes since the last call to the server
      virtual void flushCursor(VNCServer* /*server*/) {}
      // True once the core can't go on (e.g. a display was rotated), so
      // that SDisplay starts a simpler one
      virtual bool failed() const { return false; }
      virtual const char* methodName() const = 0;
    };

    class QueryConnectionHandler {
    public:
      virtual ~QueryConnectionHandler() {}
      virtual void queryConnection(rfb::SConnection* conn) = 0;
      virtual bool decidesAccess() const { return false; }
      virtual void connectionClosed(rfb::SConnection* /*conn*/) {}
    };

    class SDisplay : public SDesktop,
      WMMonitor::Notifier,
      Clipboard::Notifier,
      public EventHandler
    {
    public:
      SDisplay();
      virtual ~SDisplay();

      // -=- SDesktop interface

      void init(VNCServer* vs) override;
      void start() override;
      void stop() override;
      void terminate() override;
      void queryConnection(rfb::SConnection* conn) override;
      bool decidesAccess() const override {
        return queryConnectionHandler && queryConnectionHandler->decidesAccess();
      }
      void connectionClosed(rfb::SConnection* conn) override {
        if (queryConnectionHandler)
          queryConnectionHandler->connectionClosed(conn);
      }
      void handleClipboardRequest() override;
      void handleClipboardAnnounce(bool available) override;
      void handleClipboardData(const char* data) override;
      void pointerEvent(const core::Point& pos,
                        uint16_t buttonmask) override;
      void keyEvent(uint32_t keysym, uint32_t keycode, bool down) override;

      // -=- Clipboard events
      
      void notifyClipboardChanged(bool available) override;

      // -=- Display events
      
      void notifyDisplayEvent(WMMonitor::Notifier::DisplayEventType evt) override;

      // -=- EventHandler interface

      HANDLE getUpdateEvent() {return updateEvent;}
      HANDLE getTerminateEvent() {return terminateEvent;}
      void processEvent(HANDLE event) override;

      // -=- Notification of whether or not SDisplay is started

      void setStatusLocation(bool* status) {statusLocation = status;}

      // -=- The current pixel buffer, for cores that provide the pixels

      DeviceFrameBuffer* pixelBuffer() {return pb;}

      // -=- Set handler for incoming connections

      // Whether remote input reaches the secure desktop (UAC, lock and
      // logon screens); on by default (HV-APP-15)
      void setRemoteSecureDesktop(bool allow) { remoteSecureDesktop = allow; }

      void setQueryConnectionHandler(QueryConnectionHandler* qch) {
        queryConnectionHandler = qch;
      }

      static core::IntParameter updateMethod;
      static core::BoolParameter disableLocalInputs;
      static core::EnumParameter disconnectAction;
      static core::BoolParameter removeWallpaper;
      static core::BoolParameter disableEffects;

      // -=- Use by VNC Config to determine whether hooks are available
      static bool areHooksAvailable();


    protected:
      bool isRestartRequired();
      void startCore();
      void stopCore();
      void restartCore();
      void recreatePixelBuffer(bool force=false);
      // Overridable so that the unit tests can use fake devices
      virtual DeviceContext* createDevice();
      virtual DeviceFrameBuffer* createPixelBuffer(DeviceContext& dc);
      bool flushChangeTracker();  // true if flushed, false if empty
      bool checkLedState();
      void flushWMCursor();

      VNCServer* server;

      // -=- Display pixel buffer
      DeviceFrameBuffer* pb;
      DeviceContext* device;

      // -=- The coordinates of Window's entire virtual Screen
      core::Rect screenRect;

      // -=- All changes are collected in UN-CLIPPED Display coords and merged
      //     When they are to be flushed to the VNCServer, they are changed
      //     to server coords and clipped appropriately.
      SimpleUpdateTracker updates;
      ClippingUpdateTracker clipper;

      // -=- Internal SDisplay implementation
      SDisplayCore* core;
      int updateMethod_;
      // The method the core actually uses, and whether a display change
      // should try the selected one again
      int coreMethod;
      bool retryCore;

      // Inputs
      SPointer* ptr;
      SKeyboard* kbd;
      Clipboard* clipboard;
      WMBlockInput* inputs;

      // Desktop state
      WMMonitor* monitor;
      bool pixelBufferFailed;

      // Desktop optimisation
      CleanDesktop* cleanDesktop;
      bool isWallpaperRemoved;
      bool areEffectsDisabled;

      // Cursor
      WMCursor* cursor;
      WMCursor::Info old_cursor;
      core::Region old_cursor_region;
      core::Point cursor_renderpos;

      // -=- Event signalled to trigger an update to be flushed
      Handle updateEvent;
      // -=- Event signalled to terminate the server
      Handle terminateEvent;

      // -=- Where to write the active/inactive indicator to
      bool* statusLocation;

      // -=- Whom to query incoming connections
      bool remoteSecureDesktop = true;
      QueryConnectionHandler* queryConnectionHandler;

      unsigned ledState;

      // The priority class to return to once nobody is connected
      DWORD normalPriority;
    };

  }
}

#endif // __RFB_SDISPLAY_H__
