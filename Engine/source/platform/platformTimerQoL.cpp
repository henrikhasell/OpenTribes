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
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_video.h>

#include <cmath>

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

   /// The performance counter as the DLL sees it on Windows, where
   /// QueryPerformanceFrequency is 10 MHz. The frame limiter compares counter
   /// ticks with nanoseconds (0x1005f1a3), so the counter's rate matters.
   const U64 kCounterFrequency = 10000000;
   U64 counter() { return SDL_GetTicksNS() / 100; }

   // setFramerateLimit's state.
   SDL_Mutex *sLimitMutex = NULL;          ///< 0x1047127c
   SDL_Condition *sLimitCondition = NULL;  ///< 0x10471280
   bool sLimitOn = false;                  ///< 0x1046ce6d
   U64 sLimitInterval = 0;                 ///< 0x10471288, nanoseconds
   U64 sLimitTimerCount = 0;               ///< 0x10471290, counter at the last timer call
   bool sLimitFrameDue = true;             ///< 0x101d6882
   S64 sLimitWaitTimeout = 0;              ///< 0x1046ced8, passed as milliseconds

   /// The display's frame period in microseconds, rounded (0x10045c20). The
   /// DLL takes it from SDL's current display mode, refresh denominator
   /// times 1000000 over numerator. Without a mode it asks Windows' display
   /// configuration instead, which is not ported; the period is then 0.
   S64 displayFramePeriod()
   {
      const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
      if(!mode || !mode->refresh_rate_numerator)
         return 0;
      const F64 period = F64(S64(mode->refresh_rate_denominator) * 1000000) / F64(mode->refresh_rate_numerator);
      return S64(std::round(period));
   }

   /// The frame limit's SDL timer (0x1005ee10). It marks a frame due, wakes
   /// the loop, and shortens its next wait by what this one overran.
   Uint64 SDLCALL limitTimer(void *, SDL_TimerID, Uint64)
   {
      if(!sLimitMutex)
         return 0;

      const U64 now = counter();
      const U64 elapsedCounts = now - sLimitTimerCount;
      sLimitTimerCount = now;
      const F64 elapsedNs = F64(elapsedCounts) / (F64(kCounterFrequency) / 1000000000.0);
      const U64 elapsed = U64(elapsedNs);

      SDL_LockMutex(sLimitMutex);
      U64 next = sLimitInterval;
      if(elapsed > next)
         next = 2 * next - elapsed;
      sLimitFrameDue = true;
      SDL_SignalCondition(sLimitCondition);
      SDL_UnlockMutex(sLimitMutex);
      return next;
   }

   // HH: Added for Tribes 2 compatibility. From the 2025 QoL patch's
   // IFC22.dll (0x1005ef50). A limit of 1000 frames or more, or of 0 or
   // less, turns it off.
   void cSetFramerateLimit(SimObject *, S32, const char **argv)
   {
      const F32 fps = F32(dAtof(argv[1]));
      if(fps >= 1000.0f || !(fps > 0.0f))
      {
         sLimitOn = false;
         if(sLimitMutex)
         {
            SDL_DestroyMutex(sLimitMutex);
            sLimitMutex = NULL;
         }
         if(sLimitCondition)
         {
            SDL_DestroyCondition(sLimitCondition);
            sLimitCondition = NULL;
         }
         sLimitFrameDue = true;
         sLimitInterval = 0;
         return;
      }

      sLimitWaitTimeout = displayFramePeriod();
      const U64 interval = U64(S64(1000000000.0f / fps));

      if(sLimitOn)
      {
         SDL_LockMutex(sLimitMutex);
         sLimitInterval = interval;
         SDL_UnlockMutex(sLimitMutex);
         return;
      }

      sLimitOn = false;
      sLimitFrameDue = true;
      sLimitInterval = interval;
      if(!sLimitMutex)
         sLimitMutex = SDL_CreateMutex();
      if(!sLimitCondition)
         sLimitCondition = SDL_CreateCondition();
      sLimitTimerCount = counter();
      SDL_AddTimerNS(sLimitInterval, limitTimer, NULL);
      sLimitOn = true;
      sLimitFrameDue = false;
   }
}

namespace QoLTiming
{
   bool gTimeEventPosted = false;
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
      sLastCount = counter();
      sCarry = 0;
   }

   void shutdown()
   {
#if defined(_WIN32)
      if(sTimerPeriodBegun)
         timeEndPeriod(sTimerPeriod);
      sTimerPeriodBegun = false;
#endif
   }

   S32 updateTime()
   {
      if(sDedicated)
         waitForDedicatedEvent();

      // The DLL's time event (0x1005f140).
      U64 now = counter();

      // With a frame limit the loop waits for the limit's timer unless a
      // frame is already due. The DLL compares the counter ticks since the
      // timer last ran with the interval in nanoseconds (0x1005f18f).
      bool frameDue = false;
      if(sLimitOn && sLimitMutex)
      {
         if(SDL_TryLockMutex(sLimitMutex))
         {
            if(now - sLimitTimerCount >= sLimitInterval || sLimitFrameDue)
               frameDue = true;
            else
            {
               frameDue = SDL_WaitConditionTimeout(sLimitCondition, sLimitMutex, S32(sLimitWaitTimeout));
               now = counter();
            }
            SDL_UnlockMutex(sLimitMutex);
         }
         else
            frameDue = true;
      }

      // Whole milliseconds, the rest carried over (0x1005f1ff to 0x1005f30f).
      // The DLL divides by the counts in a millisecond, the frequency over
      // 1000 (0x1005f277).
      const U64 countsPerMs = kCounterFrequency / 1000;
      const U64 elapsed = now - sLastCount + sCarry;
      sLastCount = now;
      if(elapsed >= countsPerMs)
      {
         sCarry = elapsed % countsPerMs;
         if(frameDue && SDL_TryLockMutex(sLimitMutex))
         {
            sLimitFrameDue = false;
            SDL_UnlockMutex(sLimitMutex);
         }
         gTimeEventPosted = true;
         return S32(elapsed / countsPerMs);
      }

      // Under a millisecond: a frame that is due still gets a time event, of
      // 0 ms (0x1005f31b to 0x1005f34a). The flag stays set.
      sCarry = elapsed;
      if(!frameDue)
      {
         if(!sLimitMutex || !SDL_TryLockMutex(sLimitMutex))
            return -1;
         const bool due = sLimitFrameDue;
         SDL_UnlockMutex(sLimitMutex);
         if(!due)
            return -1;
      }
      gTimeEventPosted = true;
      return 0;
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
