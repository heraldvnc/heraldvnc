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

// -=- SDisplayCoreDXGI.h
//
// SDisplayCore that captures with DXGI Desktop Duplication. A worker
// thread waits for frames from every output, copies just their dirty
// rectangles into a back buffer and wakes the SDisplay, which then
// copies the changed region into its pixel buffer on its own thread.
// The pixel buffer is then never written while the server reads it.

#ifndef __RFB_SDISPLAY_CORE_DXGI_H__
#define __RFB_SDISPLAY_CORE_DXGI_H__

#include <mutex>
#include <thread>
#include <vector>

#include <core/Region.h>

#include <rfb_win32/Handle.h>
#include <rfb_win32/SDisplay.h>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11Texture2D;
struct IDXGIOutput1;
struct IDXGIOutputDuplication;

namespace rfb {
  namespace win32 {

    class SDisplayCoreDXGI : public SDisplayCore {
    public:
      // Throws if duplication can't be started for any output
      SDisplayCoreDXGI(SDisplay* display, UpdateTracker* ut);
      ~SDisplayCoreDXGI();

      void setScreenRect(const core::Rect& screenRect_) override;
      void flushUpdates() override;
      bool providesPixels() const override { return true; }
      const char* methodName() const override { return "DXGI"; }

    private:
      struct Output {
        IDXGIOutput1* output;
        ID3D11Device* device;
        ID3D11DeviceContext* context;
        IDXGIOutputDuplication* dup;
        ID3D11Texture2D* staging;
        core::Rect rect;          // in screen coordinates
        bool systemMemory;
        bool fresh;               // next frame updates the whole output
      };

      bool openOutputs();
      void closeOutputs();
      bool captureFrame(Output& o, unsigned timeoutMs);
      void copyRect(const uint8_t* src, int srcStride, const Output& o,
                    const core::Rect& r);
      void threadMain();

      SDisplay* display;
      UpdateTracker* updateTracker;

      // Owned by the worker after construction
      std::vector<Output> outputs;

      // Shared with the worker, under mutex
      std::mutex mutex;
      core::Rect screenRect;
      std::vector<uint8_t> back;   // screenRect-sized, 32 bpp BGRX
      int backStride;
      core::Region changed;        // screen coordinates
      bool reopen;
      // The update event is set once per batch of changes, not for every
      // frame: SDisplay's event comes before the sockets' in the event
      // loop, so setting it all the time would starve them
      bool signalled;

      Handle stopEvent;
      std::thread* thread;
    };

  };
};

#endif
