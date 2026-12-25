// HH: Added for Tribes 2 compatibility.
// The timer settings of the TribesNext QoL patch (IFC22.dll, the 2025 build).
#ifndef _PLATFORMTIMERQOL_H_
#define _PLATFORMTIMERQOL_H_

#ifdef TRIBESNEXT_QOL

namespace QoLTiming
{
   /// Sets the timer period and the console interval as IFC22.dll does when
   /// the engine starts (0x100604f0). Call before any script runs.
   void init(bool dedicated);

   /// Gives back the timer period on Windows.
   void shutdown();
}

#endif // TRIBESNEXT_QOL
#endif // _PLATFORMTIMERQOL_H_
