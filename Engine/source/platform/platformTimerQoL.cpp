// HH: Added for Tribes 2 compatibility.
// The timer settings of the TribesNext QoL patch (IFC22.dll, the 2025 build),
// set up by 0x100604f0. The DLL calls it from its hook on the engine's library
// start-up (0x10060c10 on 0x005c38a0), so it runs once, before
// console_start.cs and before any prefs file:
//
// - The timer period is timeGetDevCaps' wPeriodMin, or 1 when the call fails
//   (0x10060509). On a dedicated server $Host::TimerPeriod replaces it when it
//   is larger (0x10060527 to 0x1006055a). The period is kept in a byte, set as
//   the SDL_TIMER_RESOLUTION hint (0x10060604) and passed to timeBeginPeriod
//   (0x10060615). The DLL never calls timeEndPeriod.
// - $pref::Engine::ConsoleInterval is read with the current interval (64) as
//   its default and capped at 32 (0x1006057b to 0x100605bc).
//   setConsoleInterval() changes it later (0x10060480).
//
// Because this runs before the prefs, $Host::TimerPeriod is only seen when it
// is set before the engine starts, which neither the scripts nor the command
// line can do. With the DLL a dedicated server therefore runs at the minimum
// period whatever its ServerPrefs.cs says, and so does OpenTribes.
//
// The same function in the DLL also registers setFramerateLimit (on a client
// only) and swaps the engine's timer for one built on the performance counter;
// those are not part of this.
#include "platform/platform.h"

#ifdef TRIBESNEXT_QOL

#include "platform/platformTimerQoL.h"
#include "console/console.h"
#include "core/strings/stringFunctions.h"

#include <SDL3/SDL_hints.h>

#if defined(_WIN32)
#include <windows.h>
#include <timeapi.h>
#elif defined(TORQUE_OS_LINUX)
#include <sys/prctl.h>
#endif

namespace
{
   /// The timer period in milliseconds (0x1046e40c, a byte).
   U8 sTimerPeriod = 1;

   /// The console interval in milliseconds (0x101d6858, 64 until set).
   S32 sConsoleInterval = 64;

#if defined(_WIN32)
   bool sTimerPeriodBegun = false;
#endif
}

namespace QoLTiming
{
   void init(bool dedicated)
   {
      // The smallest period the system timer offers. Linux has no system
      // timer period, so it takes the DLL's fallback of 1.
      U8 period = 1;
#if defined(_WIN32)
      TIMECAPS caps;
      if(timeGetDevCaps(&caps, sizeof(caps)) == TIMERR_NOERROR)
         period = U8(caps.wPeriodMin);
#endif
      const U8 minimumPeriod = period;

      if(dedicated)
      {
         // Compared as an int, then kept as its low byte.
         if(Con::getIntVariable("$Host::TimerPeriod", period) > S32(period))
            period = U8(Con::getIntVariable("$Host::TimerPeriod", period));
      }
      sTimerPeriod = period;

      S32 interval = Con::getIntVariable("$pref::Engine::ConsoleInterval", sConsoleInterval);
      if(interval > 32)
         interval = 32;
      sConsoleInterval = interval;

      char buffer[32];
      dSprintf(buffer, sizeof(buffer), "%d", S32(sTimerPeriod));
      SDL_SetHint(SDL_HINT_TIMER_RESOLUTION, buffer);

#if defined(_WIN32)
      sTimerPeriodBegun = timeBeginPeriod(sTimerPeriod) == TIMERR_NOERROR;
#elif defined(TORQUE_OS_LINUX)
      // Linux has no system timer period: a thread's sleeps and timed waits
      // end when they are due, give or take its timer slack (50 us by
      // default). The slack is the nearest thing to a period, since it is how
      // late the kernel may let a timer fire, so a period set above the
      // minimum becomes the slack. At the minimum the default slack is kept:
      // it is already finer than the 1 ms Windows gives at best, and making
      // it 1 ms would undo what timeBeginPeriod is there for.
      if(period > minimumPeriod)
         prctl(PR_SET_TIMERSLACK, (unsigned long)period * 1000000UL, 0, 0, 0);
#endif
      TORQUE_UNUSED(minimumPeriod);
   }

   void shutdown()
   {
#if defined(_WIN32)
      if(sTimerPeriodBegun)
         timeEndPeriod(sTimerPeriod);
      sTimerPeriodBegun = false;
#endif
   }
}

// HH: Added for Tribes 2 compatibility. From the 2025 QoL patch's IFC22.dll
// (0x10060480, registered at 0x100605d9). In the DLL the interval is the
// repeat of the libuv timer that polls the Windows console (0x1005fc40, which
// calls 0x00554fa0). OpenTribes has no such console, so only the value and its
// pref are kept.
ConsoleFunction( setConsoleInterval, void, 2, 2, "setConsoleInterval(interval_ms);" )
{
   const S32 interval = dAtoi(argv[1]);
   if(U32(interval - 32) > 968)
   {
      Con::errorf("Invalid update rate!");
      return;
   }

   if(interval == sConsoleInterval)
      return;

   sConsoleInterval = interval;
   Con::setIntVariable("$pref::Engine::ConsoleInterval", sConsoleInterval);
}

#endif // TRIBESNEXT_QOL
