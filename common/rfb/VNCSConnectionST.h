/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
 * Copyright 2009-2019 Pierre Ossman for Cendio AB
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

//
// VNCSConnectionST is our derived class of SConnection for VNCServerST - there
// is one for each connected client.  We think of VNCSConnectionST as part of
// the VNCServerST implementation, so its methods are allowed full access to
// members of VNCServerST.
//

#ifndef __RFB_VNCSCONNECTIONST_H__
#define __RFB_VNCSCONNECTIONST_H__

#include <map>

#include <core/Timer.h>

#include <rfb/Congestion.h>
#include <rfb/EncodeManager.h>
#include <rfb/LatencyStats.h>
#include <rfb/PointerQueue.h>
#include <rfb/SConnection.h>

namespace rfb {
  class VNCServerST;

  class VNCSConnectionST : public SConnection,
                           public core::Timer::Callback {
  public:
    VNCSConnectionST(VNCServerST* server_, network::Socket* s, bool reverse,
                     AccessRights ar);
    virtual ~VNCSConnectionST();

    // SConnection methods

    bool accessCheck(AccessRights ar) const override;
    bool isReverseConnection() const override { return reverseConnection; }

    // Where it comes from, for the limits before login: its address (or
    // IPv6 /64), and whether that is a trusted gateway
    void setLoginSource(const std::string& group, bool gateway) {
      loginGroup_ = group; fromGateway_ = gateway;
    }
    const std::string& loginGroup() const { return loginGroup_; }
    bool fromGateway() const { return fromGateway_; }

    // A gateway's users aren't blacklisted, so each failure costs time
    unsigned authFailureDelay() const override {
      return fromGateway_ ? 2000 : 100;
    }
    // Losing key or pointer rights also lets go of what is held down
    void setAccessRights(AccessRights ar) override;
    void close(const char* reason) override;

    // Methods called from VNCServerST.  None of these methods ever knowingly
    // throw an exception.

    // init() must be called to initialise the protocol.  If it fails it
    // returns false, and close() will have been called.
    bool init();

    // processSocketReadEvent() processes incoming messages from the
    // client, invoking various callbacks as a result.  It continues to
    // process messages until reading might block.  shutdown() will be
    // called on the connection's Socket if an error occurs, via the
    // close() call.
    void processSocketReadEvent();
    void securityReady() override { processSocketReadEvent(); }

    // processSocketWriteEvent() pushes any unwritten data on to the
    // network.
    void processSocketWriteEvent();

    // Called when the underlying pixelbuffer is resized or replaced.
    void pixelBufferChange();

    // Wrappers to make these methods "safe" for VNCServerST.
    void writeFramebufferUpdateOrClose();
    void screenLayoutChangeOrClose(uint16_t reason);
    void setCursorOrClose();
    void bellOrClose();
    void setDesktopNameOrClose(const char *name);
    void setLEDStateOrClose(unsigned int state);
    void approveConnectionOrClose(bool accept, const char* reason);
    void requestClipboardOrClose();
    void announceClipboardOrClose(bool available);
    void sendClipboardDataOrClose(const char* data);
    void desktopReadyOrClose();

    // The following methods never throw exceptions

    // getComparerState() returns if this client would like the framebuffer
    // comparer to be enabled.
    bool getComparerState();

    // renderedCursorChange() is called whenever the server-side rendered
    // cursor changes shape or position.  It ensures that the next update will
    // clean up the old rendered cursor and if necessary draw the new rendered
    // cursor.
    void renderedCursorChange();

    // cursorPositionChange() is called whenever the cursor has changed position by
    // the server.  If the client supports being informed about these changes then
    // it will arrange for the new cursor position to be sent to the client.
    void cursorPositionChange();

    // needRenderedCursor() returns true if this client needs the server-side
    // rendered cursor.  This may be because it does not support local cursor
    // or because the current cursor position has not been set by this client.
    bool needRenderedCursor();

    // Change tracking

    void add_changed(const core::Region& region) { updates.add_changed(region); }
    // noteChange() is called before add_changed()/add_copied() when
    // latency statistics are on, with the time the change was reported
    void noteChange(LatencyStats::TimePoint when);
    void add_copied(const core::Region& dest, const core::Point& delta) {
      updates.add_copied(dest, delta);
    }

  private:
    using SConnection::approveConnection;
    using SConnection::requestClipboard;
    using SConnection::announceClipboard;
    using SConnection::sendClipboardData;

    // SConnection callbacks

    // These methods are invoked as callbacks from processMsg(
    void authSuccess() override;
    void queryConnection() override;
    void clientReady(bool shared) override;
    void setPixelFormat(const PixelFormat& pf) override;
    void pointerEvent(const core::Point& pos,
                      uint16_t buttonMask) override;
    void keyEvent(uint32_t keysym, uint32_t keycode,
                  bool down) override;
    void framebufferUpdateRequest(const core::Rect& r,
                                  bool incremental) override;
    void setDesktopSize(int fb_width, int fb_height,
                        const ScreenSet& layout) override;
    void fence(uint32_t flags, unsigned len,
               const uint8_t data[]) override;
    void enableContinuousUpdates(bool enable,
                                 int x, int y, int w, int h) override;
    void handleClipboardRequest() override;
    void handleClipboardAnnounce(bool available) override;
    void handleClipboardData(const char* data) override;
    void supportsLocalCursor() override;
    void supportsFence() override;
    void supportsContinuousUpdates() override;
    void supportsLEDState() override;

    // Timer callbacks
    void handleTimeout(core::Timer* t) override;

    // Internal methods

    bool isShiftPressed();
    void releaseKeys(const char* why);

    // Congestion control
    void writeRTTPing();
    bool isCongested();

    // writeFramebufferUpdate() attempts to write a framebuffer update to the
    // client.

    void writeFramebufferUpdate();
    void writeNoDataUpdate();
    void writeDataUpdate();
    void checkLatencySent();
    void writeLosslessRefresh();

    void screenLayoutChange(uint16_t reason);
    void setCursor();
    void setCursorPos();
    void setDesktopName(const char *name);
    void setLEDState(unsigned int state);
    void desktopReady() override;

  private:
    bool reverseConnection;
    std::string loginGroup_;
    bool fromGateway_;

    bool inProcessMessages;

    bool pendingSyncFence, syncFence;
    uint32_t fenceFlags;
    unsigned fenceDataLen;
    uint8_t *fenceData;

    Congestion congestion;
    core::Timer congestionTimer;
    core::Timer losslessTimer;

    VNCServerST* server;
    SimpleUpdateTracker updates;
    core::Region requested;
    bool updateRenderedCursor, removeRenderedCursor;
    core::Region damagedCursorRegion;
    bool continuousUpdates;
    core::Region cuRegion;
    EncodeManager encodeManager;

    // Latency statistics: the oldest change not yet encoded, and the
    // update being written to the socket
    bool latencyPending, latencySending;
    LatencyStats::TimePoint pendingSince, sendingSince, encodedAt;

    std::map<uint32_t, uint32_t> pressedKeys;

    core::Timer idleTimer;

    time_t pointerEventTime;
    core::Point pointerEventPos;
    PointerQueue pointerQueue;
    bool clientHasCursor;

    std::string closeReason;
  };
}
#endif
