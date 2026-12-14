/* Copyright (C) 2002-2005 RealVNC Ltd.  All Rights Reserved.
 * Copyright 2009-2014 Pierre Ossman for Cendio AB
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

#ifndef __CCONN_H__
#define __CCONN_H__

#include <chrono>
#include <memory>

#include <FL/Fl.H>

#include <core/Timer.h>

#include <rfb/CConnection.h>

namespace network { class Socket; }

class AudioOutput;
class DesktopWindow;
class Fl_Window;
class Fl_Box;

class CConn : public rfb::CConnection
{
public:
  CConn();
  ~CConn();

  // With waitForServer, a host that doesn't answer is tried again every
  // few seconds until it does or the user cancels (after Reconnect)
  void connect(const char* vncServerName, network::Socket* sock=nullptr,
               bool waitForServer=false);

  std::string connectionInfo();

  unsigned getUpdateCount();
  unsigned getPixelCount();
  unsigned getPosition();

protected:

  // Callback when socket is ready (or broken)
  static void socketEvent(FL_SOCKET fd, void *data);

  void processNextMsg(core::Timer*);

  // CConnection callback methods

  void getUserPasswd(std::string *user, std::string *password) override;
  bool verifyCertificate(unsigned int status,
                         const uint8_t* certificate,
                         size_t length) override;
  bool verifyHostKey(const uint8_t* key, size_t length,
                     const char* fingerprint) override;

  void initDone() override;

  void setExtendedDesktopSize(unsigned reason, unsigned result,
                              int w, int h,
                              const rfb::ScreenSet& layout) override;

  void setName(const char* name) override;

  void bell() override;

  void framebufferUpdateStart() override;
  void framebufferUpdateEnd() override;
  bool dataRect(const core::Rect& r, int encoding) override;

  void setCursor(int width, int height, const core::Point& hotspot,
                 const uint8_t* data) override;
  void setCursorPos(const core::Point& pos) override;

  void setLEDState(unsigned int state) override;

  void handleClipboardRequest() override;
  void handleClipboardAnnounce(bool available) override;
  void handleClipboardData(const char* data) override;

  void handleAudioBegin() override;
  void handleAudioEnd() override;
  void handleAudioData(const uint8_t* data, size_t length) override;

private:

  void resizeFramebuffer() override;

  void updateEncoding();
  void updateCompressLevel();
  void updateQualityLevel();
  void updatePixelFormat();

  static void handleOptions(void *data);

  static void handleUpdateTimeout(void *data);

  // Connecting happens on a thread of its own, so the viewer keeps
  // answering (and can be cancelled) while a slow or silent host is
  // tried; checkConnect() picks up the result on the GUI thread
  struct Connecting;
  void startConnect(const char* vncServerName);
  void launchConnect();
  static void checkConnect(void* data);
  static void retryConnect(void* data);
  static void cancelConnect(Fl_Widget* widget, void* data);
  void connected(network::Socket* socket);

private:
  std::string serverHost;
  int serverPort;
  network::Socket* sock;
  std::shared_ptr<Connecting> connecting;
  Fl_Window* connectingWindow;
  Fl_Box* connectingText;
  bool waitForServer;
  std::chrono::steady_clock::time_point connectStarted;
  core::MethodTimer<CConn> msgTimer;

  DesktopWindow *desktop;

  AudioOutput *audioOutput;

  unsigned updateCount;
  unsigned pixelCount;

  int lastServerEncoding;

  struct timeval updateStartTime;
  size_t updateStartPos;
  unsigned long long bpsEstimate;

  static std::string savedUsername;
  static std::string savedPassword;
};

#endif
