// onechanbara - ReXGlue Recompiled Project

#include <rex/ppc/midasm.h>

#include "generated/default/onechanbara_funcs.h"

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
