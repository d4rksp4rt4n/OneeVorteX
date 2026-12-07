// onechanbara - ReXGlue Recompiled Project

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>

#include <rex/logging/log_category.h>
#include <rex/ppc/midasm.h>

#include "generated/default/onechanbara_funcs.h"

// Frame pacing: the frame tick (sub_82627B00, run by the game's tick thread) re-arms a one-shot
// timer for 1/60 s *after* each tick and then releases the main loop's frame semaphore. So every
// frame also pays the host's timer wake-up latency (~0.8 ms), which settles at 17.5 ms frames,
// 57 FPS. Hand the timer the time left to a fixed schedule instead, so latency doesn't accumulate.
// Ticks stay at least a period minus 1 ms apart (enough to absorb the latency): the console never
// ticks closer than a period, and a late tick restarts the schedule instead of bursting to catch up.
// Limitation: game logic advances a fixed step per tick, so a faster tick only speeds the game up;
// 120 FPS would need the update/render split plus interpolation.
REX_MIDASM_HOOK(FrameTickSchedule, (PPCRegister& r4)) {
  if (r4.s64 <= 0) return;  // the game's own no-wait mode
  using Clock = std::chrono::steady_clock;
  using std::chrono::milliseconds, std::chrono::nanoseconds;
  static Clock::time_point next;
  const nanoseconds period(r4.s64 * 100);  // due time, 100 ns units
  const nanoseconds shortest = period - milliseconds(1);
  const auto now = Clock::now();
  next += period;
  nanoseconds due = std::chrono::duration_cast<nanoseconds>(next - now);
  if (due < shortest || due > period) {
    due = std::clamp(due, shortest, period);
    next = now + due;
  }
  r4.s64 = due.count() / 100;
}
REX_MIDASM_AT(FrameTickSchedule, 0x82627B50, before, r4);

// NaN world position crash: sub_822B6538 samples a 3-byte-per-texel map (ground lighting) at an
// object's X/Z. Its range checks use bge/bgt, which a NaN passes, then fctiwz(NaN) = INT_MIN
// indexes far outside the map and the read faults. The NaN came from fast host vector math (fixed
// by [vector_math] exact in the manifest); this stays as a safety net. Treat NaN as off the map
// (return 1, the out-of-range path) and log the guest call chain once, in case another NaN source
// shows up.
REX_MIDASM_BRANCH(MapSampleNanGuard, (PPCContext& c, const u8* r13_host)) {
  if (!std::isnan(c.f11.f64) && !std::isnan(c.f13.f64)) return false;
  static std::atomic_flag logged;
  if (!logged.test_and_set()) {
    const u8* base = r13_host - c.r13.u32;
    auto load32 = [base](u32 a) {
      const u8* p = base + a;
      return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | p[3];
    };
    u32 lr[6] = {};
    u32 frame = c.r1.u32 + static_cast<u32>(rex::ppc::kRedZone);
    for (u32& slot : lr) {  // back chain at 0(r1), saved LR at -8 from the caller's frame
      const u32 back = load32(frame);
      if (back <= frame || back - frame > 0x100000) break;
      slot = load32(back - 8);
      frame = back;
    }
    REXLOG_WARN("NaN map sample position ({}, {}), chain {:08X} {:08X} {:08X} {:08X} {:08X} {:08X}",
                c.f11.f64, c.f13.f64, lr[0], lr[1], lr[2], lr[3], lr[4], lr[5]);
  }
  return true;
}
REX_MIDASM_AT(MapSampleNanGuard, 0x822B6598, before, 0x822B6570, ctx, r13);

// Same map, ray march (sub_822B7548, segment v1 -> v2): a NaN endpoint passes its range checks the
// same way and faults the read, and a NaN length would never finish stepping. Take its normal
// "reached the end" exit (li r3,2) right after the register-save prologue.
REX_MIDASM_BRANCH(MapRayNanGuard, (PPCContext& c)) {
  for (int i = 1; i < 4; ++i)  // host lanes 3..1 hold guest x..z (registers are byte reversed)
    if (std::isnan(c.v1.f32[i]) || std::isnan(c.v2.f32[i])) return true;
  return false;
}
REX_MIDASM_AT(MapRayNanGuard, 0x822B7550, before, 0x822B780C, ctx);

// The game's SetWaitableTimer wrapper (sub_82656528) re-arms timers with a no-op APC
// (sub_82237BB0 is a bare blr) and waits on them non-alertably, so the APC never runs. The console
// kernel cancels a timer's pending APC on re-arm; ReXGlue 0.13.1 queues a new one per fire. The
// movie player re-arms in a tight loop, so APCs pile up on the main thread until the guest heap is
// exhausted ("EnqueueAPC: allocation failed", then "Thread creation failed" and a crash right after
// the first story text). Dropping a no-op APC changes nothing the game can observe.
// Game-side workaround; remove once the SDK cancels pending timer APCs on NtSetTimerEx.
REX_MIDASM_HOOK(TimerDropNopApc, (PPCRegister& r5)) {
  if (r5.u32 == 0x82237BB0) r5.u64 = 0;
}
REX_MIDASM_AT(TimerDropNopApc, 0x8265654C, before, r5);

// Movie skip race: the main thread's movie Close (sub_82630098) stops + releases the player and
// clears its pointer (+4), while the movie worker's state machine (sub_8262FD18, stop state) reloads
// +4 and calls Stop on it unguarded. PC thread timing hits the window, crashing on a null read right
// after skipping a movie. If the player is already gone, skip the redundant Stop and go to state 9.
REX_MIDASM_BRANCH(MovieStopNullGuard, (u32 player)) { return player == 0; }
REX_MIDASM_AT(MovieStopNullGuard, 0x8262FEB0, before, 0x8262FEB4, r3);
