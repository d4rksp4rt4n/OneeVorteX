// onechanbara - ReXGlue Recompiled Project

#include <algorithm>
#include <chrono>

#include <rex/ppc/midasm.h>

#include "generated/default/onechanbara_funcs.h"

// Frame pacing: the frame tick (sub_82627B00, run by the game's tick thread) re-arms a one-shot
// timer for 1/60 s *after* each tick and then releases the main loop's frame semaphore. So every
// frame also pays the host's timer wake-up latency (~0.8 ms), which settles at 17.5 ms frames,
// 57 FPS. Hand the timer the time left to a fixed schedule instead, so latency doesn't accumulate.
// A stall longer than a frame restarts the schedule rather than bursting to catch up.
// Limitation: game logic advances a fixed step per tick, so a faster tick only speeds the game up;
// 120 FPS would need the update/render split plus interpolation.
REX_MIDASM_HOOK(FrameTickSchedule, (PPCRegister& r4)) {
  if (r4.s64 <= 0) return;  // the game's own no-wait mode
  using Clock = std::chrono::steady_clock;
  static Clock::time_point next;
  const auto period = std::chrono::nanoseconds(r4.s64 * 100);  // due time, 100 ns units
  const auto now = Clock::now();
  next += period;
  if (next + period < now) next = now + period;
  r4.s64 = std::max<long long>(1, std::chrono::duration_cast<std::chrono::nanoseconds>(next - now).count() / 100);
}
REX_MIDASM_AT(FrameTickSchedule, 0x82627B50, before, r4);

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
