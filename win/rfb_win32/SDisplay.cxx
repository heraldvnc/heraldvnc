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

// -=- SDisplay.cxx
//
// The SDisplay class encapsulates a particular system display.

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <assert.h>

#include <memory>

#include <core/LogWriter.h>
#include <core/i18n.h>
#include <core/string.h>

#include <rfb_win32/SDisplay.h>
#include <rfb_win32/Service.h>
#include <rfb_win32/TsSessions.h>
#include <rfb_win32/CleanDesktop.h>
#include <rfb_win32/CurrentUser.h>
#include <rfb_win32/MonitorInfo.h>
#include <rfb_win32/SDisplayCoreDXGI.h>
#include <rfb_win32/SDisplayCorePolling.h>
#include <rfb_win32/SDisplayCoreWMHooks.h>
#include <rfb/VNCServer.h>
#include <rfb/ledStates.h>


using namespace core;
using namespace rdr;
using namespace rfb;
using namespace rfb::win32;

static LogWriter vlog("SDisplay");

// - SDisplay-specific configuration options

IntParameter rfb::win32::SDisplay::updateMethod("UpdateMethod",
  _("How to discover desktop updates; 0 - Polling, 1 - Application hooking, 2 - Driver hooking, 3 - DXGI Desktop Duplication"),
  3, 0, 3);
BoolParameter rfb::win32::SDisplay::disableLocalInputs("DisableLocalInputs",
  _("Disable local keyboard and pointer input while the server is in use"), false);
EnumParameter rfb::win32::SDisplay::disconnectAction("DisconnectAction",
  core::format("%s (%s)",
    _("Action to perform when all clients have disconnected"),
    "None, Lock, Logoff").c_str(),
  {"None", "Lock", "Logoff"}, "None");
StringParameter displayDevice("DisplayDevice",
  _("Display device name of the monitor to be remoted, or empty to export the whole desktop"), "");
BoolParameter rfb::win32::SDisplay::removeWallpaper("RemoveWallpaper",
  _("Remove the desktop wallpaper when the server is in use"), false);
BoolParameter rfb::win32::SDisplay::disableEffects("DisableEffects",
  _("Disable desktop user interface effects when the server is in use"), false);


//////////////////////////////////////////////////////////////////////////////
//
// SDisplay
//

// The fastest refresh rate of the monitors, or 0 if unknown
static BOOL CALLBACK addRefreshRate(HMONITOR mon, HDC, LPRECT, LPARAM data)
{
  MONITORINFOEX mi;
  DEVMODE dm;
  int* fastest = (int*)data;

  mi.cbSize = sizeof(mi);
  if (!GetMonitorInfo(mon, &mi))
    return TRUE;
  memset(&dm, 0, sizeof(dm));
  dm.dmSize = sizeof(dm);
  // 0 and 1 mean "the hardware's default"
  if (EnumDisplaySettings(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) &&
      (dm.dmDisplayFrequency > 1) && ((int)dm.dmDisplayFrequency > *fastest))
    *fastest = dm.dmDisplayFrequency;
  return TRUE;
}

static int fastestRefreshRate()
{
  int fastest = 0;
  EnumDisplayMonitors(nullptr, nullptr, addRefreshRate, (LPARAM)&fastest);
  return fastest;
}


// -=- Constructor/Destructor

SDisplay::SDisplay()
  : server(nullptr), pb(nullptr), device(nullptr),
    core(nullptr), coreMethod(0), retryCore(false),
    ptr(nullptr), kbd(nullptr), clipboard(nullptr),
    inputs(nullptr), monitor(nullptr), pixelBufferFailed(false),
    cleanDesktop(nullptr), cursor(nullptr),
    statusLocation(nullptr), queryConnectionHandler(nullptr), ledState(0),
    normalPriority(0)
{
  updateEvent.h = CreateEvent(nullptr, TRUE, FALSE, nullptr);
  terminateEvent.h = CreateEvent(nullptr, TRUE, FALSE, nullptr);
}

SDisplay::~SDisplay()
{
  // XXX when the VNCServer has been deleted with clients active, stop()
  // doesn't get called - this ought to be fixed in VNCServerST.  In any event,
  // we should never call any methods on VNCServer once we're being deleted.
  // This is because it is supposed to be guaranteed that the SDesktop exists
  // throughout the lifetime of the VNCServer.  So if we're being deleted, then
  // the VNCServer ought not to exist and therefore we shouldn't invoke any
  // methods on it.  Setting server to zero here ensures that stop() doesn't
  // call setPixelBuffer(0) on the server.
  server = nullptr;
  if (core) stop();
  delete pb;
  delete device;
}


// -=- SDesktop interface

void SDisplay::init(VNCServer* vs)
{
  server = vs;
}

void SDisplay::start()
{
  vlog.debug("Starting");

  // Try to make session zero the console session
  if (!inConsoleSession())
    setConsoleSession();

  // Start the SDisplay core
  startCore();

  // While someone is connected, get the CPU before background work, and
  // don't let the display turn off (this thread's state, undone in stop()).
  // stop() returns to the priority we were started with (below normal
  // from the Task Scheduler, normal from the service).
  normalPriority = GetPriorityClass(GetCurrentProcess());
  if (!SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS))
    vlog.debug("SetPriorityClass failed: %lu", GetLastError());
  SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED);

  vlog.debug("Started");

  if (statusLocation) *statusLocation = true;
}

void SDisplay::stop()
{
  vlog.debug("Stopping");

  // If we successfully start()ed then perform the DisconnectAction
  if (core) {
    CurrentUserToken cut;
    if (disconnectAction == "Logoff") {
      if (!cut.h)
        vlog.info(_("Ignoring DisconnectAction=Logoff - no current user"));
      else
        ExitWindowsEx(EWX_LOGOFF, 0);
    } else if (disconnectAction == "Lock") {
      if (!cut.h) {
        vlog.info(_("Ignoring DisconnectAction=Lock - no current user"));
      } else {
        LockWorkStation();
      }
    }
  }

  // Stop the SDisplayCore
  if (server)
    server->setPixelBuffer(nullptr);
  stopCore();

  // Back to normal now that nobody is connected
  if (normalPriority) {
    SetPriorityClass(GetCurrentProcess(), normalPriority);
    normalPriority = 0;
  }
  SetThreadExecutionState(ES_CONTINUOUS);

  // The server no longer refers to the pixel buffer, so it can go
  delete pb; pb = nullptr;
  delete device; device = nullptr;

  vlog.debug("Stopped");

  if (statusLocation) *statusLocation = false;
}

void SDisplay::terminate()
{
  SetEvent(terminateEvent);
}


void SDisplay::queryConnection(rfb::SConnection* conn)
{
  assert(server != nullptr);

  if (queryConnectionHandler) {
    queryConnectionHandler->queryConnection(conn);
    return;
  }

  server->approveConnection(conn, true);
}


void SDisplay::startCore() {

  // Currently, we just check whether we're in the console session, and
  //   fail if not
  if (!inConsoleSession())
    throw std::runtime_error(_("Console is not session zero - reconnect to restore Console session"));
  
  // Switch to the current input desktop
  if (rfb::win32::desktopChangeRequired()) {
    if (!rfb::win32::changeDesktop())
      throw std::runtime_error(_("Unable to switch into input desktop"));
  }

  // Initialise the change tracker and clipper
  updates.clear();
  clipper.setUpdateTracker(server);

  // Create the framebuffer object
  recreatePixelBuffer(true);

  // Updates faster than the display refreshes only cost CPU
  if (server)
    server->setFrameRateLimit(fastestRefreshRate());

  // Create the SDisplayCore
  updateMethod_ = updateMethod;
  retryCore = false;
  int tryMethod = updateMethod_;
  while (!core) {
    try {
      if (tryMethod == 3)
        core = new SDisplayCoreDXGI(this, &updates);
      else if (tryMethod == 1)
        core = new SDisplayCoreWMHooks(this, &updates);
      else
        core = new SDisplayCorePolling(this, &updates);
      core->setScreenRect(screenRect);
    } catch (std::exception& e) {
      delete core; core = nullptr;
      if (tryMethod == 0)
        throw std::runtime_error(_("Unable to access desktop"));
      tryMethod--;
      vlog.error("%s", e.what());
    }
  }
  coreMethod = tryMethod;
  vlog.info("Capturing with %s", core->methodName());

  // Don't grab with GDI over what the core provides
  if (pb)
    pb->setExternalSource(core->providesPixels());

  // Start display monitor, clipboard handler and input handlers
  monitor = new WMMonitor;
  monitor->setNotifier(this);
  clipboard = new Clipboard;
  clipboard->setNotifier(this);
  ptr = new SPointer;
  kbd = new SKeyboard;
  inputs = new WMBlockInput;
  cursor = new WMCursor;

  // Apply desktop optimisations
  cleanDesktop = new CleanDesktop;
  if (removeWallpaper)
    cleanDesktop->disableWallpaper();
  if (disableEffects)
    cleanDesktop->disableEffects();
  isWallpaperRemoved = removeWallpaper;
  areEffectsDisabled = disableEffects;

  checkLedState();
  if (server)
    server->setLEDState(ledState);
}

// NB: The pixel buffer is kept, as the server may still be using it.
//     It is replaced by recreatePixelBuffer(), or freed by stop().
void SDisplay::stopCore() {
  if (core)
    vlog.debug("Stopping %s", core->methodName());
  delete core; core = nullptr;
  delete monitor; monitor = nullptr;
  delete clipboard; clipboard = nullptr;
  delete inputs; inputs = nullptr;
  delete ptr; ptr = nullptr;
  delete kbd; kbd = nullptr;
  delete cleanDesktop; cleanDesktop = nullptr;
  delete cursor; cursor = nullptr;
  ResetEvent(updateEvent);
}


bool SDisplay::isRestartRequired() {
  // - We must restart the SDesktop if:
  // 1. We are no longer in the input desktop.
  // 2. The any setting has changed.

  // - Check that our session is the Console
  if (!inConsoleSession())
    return true;

  // - Check that the last display change was handled
  if (pixelBufferFailed)
    return true;

  // - Check that the core can go on, and whether a display change may
  //   let the selected method work again
  if (core && core->failed())
    return true;
  if (retryCore)
    return true;

  // - Check that we are in the input desktop
  if (rfb::win32::desktopChangeRequired())
    return true;

  // - Check that the update method setting hasn't changed
  //   NB: updateMethod reflects the *selected* update method, not
  //   necessarily the one in use, since we fall back to simpler
  //   methods if more advanced ones fail!
  if (updateMethod_ != updateMethod)
    return true;

  // - Check that the desktop optimisation settings haven't changed
  //   This isn't very efficient, but it shouldn't change very often!
  if ((isWallpaperRemoved != removeWallpaper) ||
      (areEffectsDisabled != disableEffects))
    return true;

  return false;
}


void SDisplay::restartCore() {
  vlog.debug("Restarting");

  // Stop the existing Core  related resources
  stopCore();
  try {
    // Start a new Core if possible
    startCore();
    vlog.debug("Restarted");
  } catch (std::exception& e) {
    // If startCore() fails then we MUST disconnect all clients,
    // to cause the server to stop() the desktop.
    // Otherwise, the SDesktop is in an inconsistent state
    // and the server will crash.
    server->closeClients(e.what());
  }
}


void SDisplay::handleClipboardRequest() {
  server->sendClipboardData(clipboard->getClipText().c_str());
}

void SDisplay::handleClipboardAnnounce(bool available) {
  // FIXME: Wait for an application to actually request it
  if (available)
    server->requestClipboard();
}

void SDisplay::handleClipboardData(const char* data) {
  clipboard->setClipText(data);
}


void SDisplay::pointerEvent(const Point& pos, uint16_t buttonmask) {
  if (!remoteSecureDesktop && !inputDesktopIsDefault())
    return;
  if (pb && pb->getRect().contains(pos)) {
    Point screenPos = pos.translate(screenRect.tl);
    // - Check that the SDesktop doesn't need restarting
    if (isRestartRequired())
      restartCore();
    if (ptr)
      ptr->pointerEvent(screenPos, buttonmask);
  }
}

void SDisplay::keyEvent(uint32_t keysym, uint32_t keycode, bool down) {
  if (!remoteSecureDesktop && !inputDesktopIsDefault())
    return;
  // - Check that the SDesktop doesn't need restarting
  if (isRestartRequired())
    restartCore();
  if (kbd)
    kbd->keyEvent(keysym, keycode, down);
}

bool SDisplay::checkLedState() {
  unsigned state = 0;

  if (GetKeyState(VK_SCROLL) & 0x0001)
    state |= ledScrollLock;
  if (GetKeyState(VK_NUMLOCK) & 0x0001)
    state |= ledNumLock;
  if (GetKeyState(VK_CAPITAL) & 0x0001)
    state |= ledCapsLock;

  if (ledState != state) {
    ledState = state;
    return true;
  }

  return false;
}


void
SDisplay::notifyClipboardChanged(bool available) {
  vlog.debug("Clipboard text changed");
  if (server)
    server->announceClipboard(available);
}


void
SDisplay::notifyDisplayEvent(WMMonitor::Notifier::DisplayEventType evt) {
  // NB: This is called from the WMMonitor's window procedure, so we
  //     can't restart the core (and delete the monitor) from here.
  //     On failure, leave it to the next update to restart.
  try {
    switch (evt) {
    case WMMonitor::Notifier::DisplaySizeChanged:
      vlog.debug("Desktop size changed");
      recreatePixelBuffer();
      // The refresh rate may have changed with the mode
      if (server)
        server->setFrameRateLimit(fastestRefreshRate());
      break;
    case WMMonitor::Notifier::DisplayPixelFormatChanged:
      vlog.debug("Desktop format changed");
      recreatePixelBuffer();
      break;
    default:
      vlog.error(_("Unknown display event received"));
    }
    // A simpler method stood in for the selected one (DXGI on a rotated
    // display): try the selected one again
    if (core && (coreMethod != updateMethod_) && !retryCore) {
      retryCore = true;
      SetEvent(updateEvent);
    }
  } catch (std::exception& e) {
    vlog.error("%s", e.what());
    pixelBufferFailed = true;
    SetEvent(updateEvent);
  }
}

void
SDisplay::processEvent(HANDLE event) {
  if (event == updateEvent) {
    vlog.write(120, "processEvent");
    ResetEvent(updateEvent);

    // - If the SDisplay isn't even started then quit now
    if (!core) {
      vlog.error(_("Desktop is not started"));
      return;
    }

    // - Ensure that the disableLocalInputs flag is respected
    inputs->blockInputs(disableLocalInputs);

    // - Only process updates if the server is ready
    if (server) {
      // - Check that the SDesktop doesn't need restarting
      if (isRestartRequired()) {
        restartCore();
        return;
      }

      // - Flush any updates from the core
      try {
        core->flushUpdates();
      } catch (std::exception& e) {
        vlog.error("%s", e.what());
        restartCore();
        return;
      }

      // Ensure the cursor is up to date
      if (core->providesCursor())
        core->flushCursor(server);
      else
        flushWMCursor();

      // Flush any changes to the server
      flushChangeTracker();

      // Forward current LED state to the server
      if (checkLedState())
        server->setLEDState(ledState);
    }
    return;
  }
  throw std::runtime_error("No such event");
}


// -=- Protected methods

void SDisplay::flushWMCursor() {
  try {
    WMCursor::Info info = cursor->getCursorInfo();
    if (old_cursor != info) {
      // Update the cursor shape if the visibility has changed
      bool set_cursor = info.visible != old_cursor.visible;
      // OR if the cursor is visible and the shape has changed.
      set_cursor |= info.visible && (old_cursor.cursor != info.cursor);

      // Update the cursor shape
      if (set_cursor)
        pb->setCursor(info.visible ? info.cursor : nullptr, server);

      // Update the cursor position
      // NB: First translate from Screen coordinates to Desktop
      Point desktopPos = info.position.translate(screenRect.tl.negate());
      server->setCursorPos(desktopPos, false);

      old_cursor = info;
    }
  } catch (std::exception& e) {
    // This fails whilst the input desktop is inaccessible, e.g.
    // during a UAC prompt, so just try again on the next update
    vlog.debug("%s", e.what());
  }
}


DeviceContext*
SDisplay::createDevice() {
  // Open the specified display device
  //   If no device is specified, open entire screen using GetDC().
  //   Opening the whole display with CreateDC doesn't work on multi-monitor
  //   systems for some reason.
  if (strlen(displayDevice) > 0) {
    vlog.info(_("Attaching to device %s"), (const char*)displayDevice);
    return new DeviceDC(displayDevice);
  }
  vlog.info(_("Attaching to virtual desktop"));
  return new WindowDC(nullptr);
}

DeviceFrameBuffer*
SDisplay::createPixelBuffer(DeviceContext& dc) {
  return new DeviceFrameBuffer(dc);
}

void
SDisplay::recreatePixelBuffer(bool force) {
  // Nothing is replaced until the new buffer is complete, so if
  // anything throws, the old pixel buffer and device stay valid.
  std::unique_ptr<DeviceContext> new_device(createDevice());

  // Get the coordinates of the specified dispay device
  Rect newScreenRect;
  if (strlen(displayDevice) > 0) {
    MonitorInfo info(displayDevice);
    newScreenRect = {info.rcMonitor.left, info.rcMonitor.top,
                     info.rcMonitor.right, info.rcMonitor.bottom};
  } else {
    newScreenRect = new_device->getClipBox();
  }

  // If nothing has changed & a recreate has not been forced, delete
  // the new device context and return
  if (pb && !force &&
    newScreenRect == screenRect &&
    new_device->getPF() == pb->getPF()) {
    pixelBufferFailed = false;
    return;
  }

  // Create a DeviceFrameBuffer attached to the new device
  vlog.debug("Creating pixel buffer");
  std::unique_ptr<DeviceFrameBuffer> new_buffer(
    createPixelBuffer(*new_device));

  // Initialise the pixels
  new_buffer->grabRegion(new_buffer->getRect());

  // Prevent future grabRect operations from throwing exceptions
  new_buffer->setIgnoreGrabErrors(true);

  // From now on the core may provide the pixels
  if (core)
    new_buffer->setExternalSource(core->providesPixels());

  // Flush any existing changes to the server
  flushChangeTracker();

  // Replace the old PixelBuffer
  DeviceFrameBuffer* old_pb = pb;
  DeviceContext* old_device = device;
  screenRect = newScreenRect;
  pb = new_buffer.release();
  device = new_device.release();
  pixelBufferFailed = false;

  // Update the clipping update tracker
  clipper.setClipRect(pb->getRect());

  // Inform the core of the changes
  if (core)
    core->setScreenRect(screenRect);

  // Inform the server of the changes
  if (server)
    server->setPixelBuffer(pb);

  // Only now that the server has the new buffer can the old one go
  vlog.debug("Deleting old pixel buffer & device");
  delete old_pb;
  delete old_device;
}

bool SDisplay::flushChangeTracker() {
  if (updates.is_empty())
    return false;

  vlog.write(120, "flushChangeTracker");

  // Translate the update coordinates from Screen coords to Desktop
  updates.translate(screenRect.tl.negate());

  // Clip the updates & flush them to the server
  updates.copyTo(&clipper);
  updates.clear();
  return true;
}
