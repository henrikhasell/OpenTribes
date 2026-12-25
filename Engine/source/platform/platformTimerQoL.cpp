// HH: Added for Tribes 2 compatibility.
// The timers and event loop of the TribesNext QoL patch (IFC22.dll, the 2025
// build).
//
// The settings come from 0x100604f0. The DLL calls it from its hook on the
// engine's library start-up (0x10060c10 on 0x005c38a0), so it runs once,
// before console_start.cs and before any prefs file:
//
// - The timer period is timeGetDevCaps' wPeriodMin, or 1 when the call fails
//   (0x10060509). On a dedicated server $Host::TimerPeriod replaces it when it
//   is larger (0x10060527 to 0x1006055a). The period is kept in a byte, set as
//   the SDL_TIMER_RESOLUTION hint (0x10060604) and passed to timeBeginPeriod
//   (0x10060615). The DLL never calls timeEndPeriod.
// - On a client it registers setFramerateLimit (0x10060576).
// - $pref::Engine::ConsoleInterval is read with the current interval (64) as
//   its default and capped at 32 (0x1006057b to 0x100605bc).
//   setConsoleInterval() changes it later (0x10060480).
//
// Because this runs before the prefs, $Host::TimerPeriod is only seen when it
// is set before the engine starts, which neither the scripts nor the command
// line can do. With the DLL a dedicated server therefore runs at the minimum
// period whatever its ServerPrefs.cs says, and so does OpenTribes.
//
// The event loop: the DLL replaces the main loop's Platform::process
// (0x005c43b4, patched at 0x10061326) with a libuv pass (0x1005fc90). A
// dedicated server blocks in uv_run(UV_RUN_ONCE) until a packet arrives on
// its libuv socket or the console timer fires; a client runs it with
// UV_RUN_NOWAIT and does not sleep. The console timer is started 128 ms after
// start-up and repeats every console interval (0x1006177b). The engine's time
// event (0x005618d0, hooked at 0x10060667) then reads the performance counter
// and posts a time event once at least 1 ms has gone by, carrying the part of
// a millisecond left over into the next one (0x1005f1ff to 0x1005f30f), where
// retail waits for more than 2 ms and drops the rest.
#include "platform/platform.h"

#ifdef TRIBESNEXT_QOL

#include "platform/platformTimerQoL.h"
#include "console/console.h"
#include "core/strings/stringFunctions.h"

#include "platform/platformNet.h"

#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_timer.h>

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

   bool sDedicated = false;

   /// When the console timer fires next, in SDL ticks (ms).
   U64 sNextConsoleTimer = 0;

   /// The performance counter at the last time event (0x1046d670) and the
   /// counts not yet turned into a millisecond (0x10471338).
   U64 sLastCount = 0;
   U64 sCarry = 0;

   /// The frame limit: the frame interval in nanoseconds (0x10471288), 0 when
   /// off, and when the next frame is due.
   U64 sFrameInterval = 0;
   U64 sNextFrame = 0;

   void waitForDedicatedEvent()
   {
      // The console timer's first wait and its repeat (0x1006176c). libuv
      // sets the next due time from when the timer ran, by the repeat at
      // that moment, so setConsoleInterval counts from the next firing.
      U64 now = SDL_GetTicks();
      if(now < sNextConsoleTimer)
      {
         // Wait for a packet until the timer is due.
         Net::waitForInput(S32(sNextConsoleTimer - now));
         now = SDL_GetTicks();
      }

      // The timer's callback polls the Windows console (0x1005fc40), which
      // OpenTribes does not have.
      if(now >= sNextConsoleTimer)
         sNextConsoleTimer = now + U64(sConsoleInterval);
   }

   void waitForFrame()
   {
      // An approximation of setFramerateLimit's pacing: the DLL wakes its
      // loop from an SDL timer of the frame interval (SDL_AddTimerNS at
      // 0x1005f04c, callback 0x1005ee10) through a condition variable
      // (0x1005f1cf). Here the loop sleeps to the next frame of the same
      // interval.
      if(!sFrameInterval)
         return;
      U64 now = SDL_GetTicksNS();
      if(now < sNextFrame)
      {
         SDL_DelayPrecise(sNextFrame - now);
         now = SDL_GetTicksNS();
      }
      sNextFrame += sFrameInterval;
      if(sNextFrame < now)
         sNextFrame = now + sFrameInterval;
   }

   // HH: Added for Tribes 2 compatibility. From the 2025 QoL patch's
   // IFC22.dll (0x1005ef50). A limit of 1000 frames or more, or of 0 or
   // less, turns it off.
   void cSetFramerateLimit(SimObject *, S32, const char **argv)
   {
      const F32 fps = F32(dAtof(argv[1]));
      if(fps >= 1000.0f || fps <= 0.0f)
      {
         sFrameInterval = 0;
         return;
      }
      if(!sFrameInterval)
         sNextFrame = SDL_GetTicksNS();
      sFrameInterval = U64(S64(1000000000.0f / fps));
   }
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

      sDedicated = dedicated;
      if(!dedicated)
         Con::addCommand("setFramerateLimit", cSetFramerateLimit, "setFramerateLimit(cpu_fps);", 2, 2);

      sNextConsoleTimer = SDL_GetTicks() + 128;
      sLastCount = SDL_GetPerformanceCounter();
      sCarry = 0;
   }

   S32 updateTime()
   {
      if(sDedicated)
         waitForDedicatedEvent();
      else
         waitForFrame();

      // Whole milliseconds of the performance counter, the rest carried over
      // (0x1005f1ff to 0x1005f30f). The DLL divides by the counts in a
      // millisecond, worked out once as the frequency over 1000 (0x1005f277).
      static const U64 sCountsPerMs = SDL_GetPerformanceFrequency() >= 1000
                                        ? SDL_GetPerformanceFrequency() / 1000 : 1;
      const U64 now = SDL_GetPerformanceCounter();
      const U64 elapsed = now - sLastCount + sCarry;
      sLastCount = now;
      if(elapsed < sCountsPerMs)
      {
         sCarry = elapsed;
         return 0;
      }
      sCarry = elapsed % sCountsPerMs;
      return S32(elapsed / sCountsPerMs);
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
// calls 0x00554fa0). On a dedicated server that timer is also what wakes the
// event loop when no packet comes; OpenTribes has no Windows console, so here
// the interval only sets that wait.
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
