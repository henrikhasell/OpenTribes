// HH: Added for Tribes 2 compatibility.
// The timers and event loop of the TribesNext QoL patch (IFC22.dll, the 2025
// build).
#ifndef _PLATFORMTIMERQOL_H_
#define _PLATFORMTIMERQOL_H_

#ifdef TRIBESNEXT_QOL

#include "platform/types.h"

namespace QoLTiming
{
   /// Sets the timer period and the console interval as IFC22.dll does when
   /// the engine starts (0x100604f0), and registers setFramerateLimit on a
   /// client. Call before any script runs.
   void init(bool dedicated);

   /// Gives back the timer period on Windows.
   void shutdown();

   /// One pass of the DLL's event loop: on a dedicated server, waits for a
   /// packet or the console timer; on a client, holds to the frame limit.
   /// Returns the whole milliseconds to post as a time event (which can be
   /// 0), or -1 for none.
   S32 updateTime();

   /// Set when updateTime posts a time event. Retail draws a frame in each
   /// time event, so the canvas draws only after one (and clears it).
   extern bool gTimeEventPosted;
}

#endif // TRIBESNEXT_QOL
#endif // _PLATFORMTIMERQOL_H_
