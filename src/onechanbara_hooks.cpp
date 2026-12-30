// onechanbara - ReXGlue Recompiled Project

#include <array>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <rex/app/app.h>
#include <rex/hid/input_system.h>
#include <rex/kernel/heap.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/midasm.h>

#include "generated/default/onechanbara_funcs.h"
#include "port_settings.h"
#include "translation.h"

// onechanbara.frame_rate: the game measures its own frame rate and scales most of its movement by a
// step, 60 / FPS (at 0x8627987C, read in about 700 places), but never lets it go below 1, so on its
// own it only runs faster past 60. Let the step go lower and tick faster. Menus, pauses, loading and
// story scenes count frames instead: they stay at 60, and only updates of the gameplay camera ask for
// the faster ticks. What still counts frames during play is adjusted further down, by FrameShare() or
// on whole 60ths of a second.
namespace {
std::atomic<int> frame_rate{60};       // the setting
std::atomic<bool> in_play{false};      // the main loop is in play, not in a title card or a menu
std::atomic<int> play_ticks{0};        // ticks left at that rate, renewed by the gameplay camera
std::atomic<bool> fast_tick{false};    // this one is
std::atomic<float> frame_share{1};     // of a 60th of a second this update covers, 1 at most
std::atomic<bool> frame_whole{true};   // a whole 60th has passed since the last update that had one
constexpr u32 kFrameStep = 0x8627987C;

float FrameShare() { return frame_share.load(std::memory_order_relaxed); }
bool FrameWhole() { return frame_whole.load(std::memory_order_relaxed); }
u32 LoadGuest32(const u8* base, u32 addr) {
  const u8* p = base + addr;
  return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | p[3];
}
void StoreGuestF32(u8* at, float value) {
  u32 bits;
  std::memcpy(&bits, &value, 4);
  for (int i = 0; i < 4; ++i) at[i] = static_cast<u8>(bits >> (24 - 8 * i));
}
}  // namespace

// Frame pacing: the frame tick (sub_82627B00, run by the game's tick thread) re-arms a one-shot
// timer for 1/60 s *after* each tick and then releases the main loop's frame semaphore. So every
// frame also pays the host's timer wake-up latency (~0.8 ms), which settles at 17.5 ms frames,
// 57 FPS. Hand the timer the time left to a fixed schedule instead, so latency doesn't accumulate.
// Ticks stay at least a period minus 1 ms apart (enough to absorb the latency): the console never
// ticks closer than a period, and a late tick restarts the schedule instead of bursting to catch up.
REX_MIDASM_HOOK(FrameTickSchedule, (PPCContext& c, u8* r13_host, PPCRegister& r4)) {
  const int rate = frame_rate;
  const bool fast = rate > 60 && r4.s64 > 0 && play_ticks > 0;
  if (fast) {
    --play_ticks;
    r4.s64 = 10'000'000 / rate;
  } else if (fast_tick) {  // back to 60: the game sets the step only during play
    StoreGuestF32(r13_host - c.r13.u32 + kFrameStep, 1);
    frame_share = 1;
    frame_whole = true;
  }
  fast_tick = fast;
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
REX_MIDASM_AT(FrameTickSchedule, 0x82627B50, before, ctx, r13, r4);

// The state of the main loop, at the start of each update: 6 is play, 5 the chapter's title card.
REX_MIDASM_HOOK(PlayState, (PPCRegister& r7)) {
  in_play = r7.u32 == 6;
  if (!in_play) play_ticks = 0;
}
REX_MIDASM_AT(PlayState, 0x8228C9AC, before, r7);

// f1 is the step the game measured; it has stored it (r17 + 0x1A98C) only if it is above 1.
REX_MIDASM_HOOK(FrameStep, (void* r17, PPCRegister& f1)) {
  static float passed = 0;
  static float ahead = 0;  // steps given beyond the time that passed: uneven ticks must not add up
  const int rate = frame_rate;
  if (rate <= 60) return;
  const bool fast = fast_tick;
  const float least = fast ? 60.0f / rate : 1.0f;
  const float due = static_cast<float>(f1.f64) - (fast ? ahead : 0);
  const float step = std::max(due, least);
  ahead = std::min(step - due, least);
  StoreGuestF32(static_cast<u8*>(r17) + 0x1A98C, step);
  passed += step;
  frame_whole = passed >= 1;
  passed -= std::floor(passed);
  frame_share = std::min(step, 1.0f);
}
REX_MIDASM_AT(FrameStep, 0x8228D460, before, r17, f1);

// What counts frames instead of using the step: counters move on whole 60ths only (undone here before
// the game adds or takes 1; a countdown that has ended goes on as it would), distances and limits a frame shrink with the share.
REX_MIDASM_HOOK(HoldCountdown, (PPCRegister& r)) { if (!FrameWhole() && r.s32 > 0) ++r.s64; }
REX_MIDASM_HOOK(HoldCounter, (PPCRegister& r)) { if (!FrameWhole()) --r.s64; }
REX_MIDASM_HOOK(ShareOfFrame, (PPCRegister& f)) { f.f64 = static_cast<float>(f.f64 * FrameShare()); }
REX_MIDASM_AT(HoldCountdown, 0x821A91CC, before, r11);  // vibration
REX_MIDASM_AT(HoldCountdown, 0x822C40C8, before, r11);  // cooldowns
REX_MIDASM_AT(HoldCountdown, 0x822C4114, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x822C4160, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8222E2FC, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x821C7A34, before, r10);  // before an enemy's next move
REX_MIDASM_AT(HoldCountdown, 0x82222604, before, r11);
REX_MIDASM_AT(HoldCounter, 0x822A17CC, before, r11);   // an effect every 30 ticks
REX_MIDASM_AT(ShareOfFrame, 0x822F1510, before, f13);  // time the player has done nothing
REX_MIDASM_AT(ShareOfFrame, 0x8261C884, before, f0);   // moving textures, such as water: across
REX_MIDASM_AT(ShareOfFrame, 0x8261C8C0, before, f0);   // and along
// A wobble: f13 is both what its angle, f7, gains a tick and its size, so take the rest off the angle
REX_MIDASM_HOOK(WobbleAngle, (PPCRegister& f7, PPCRegister& f13)) {
  f7.f64 = static_cast<float>(f7.f64 - f13.f64 * (1 - FrameShare()));
}
REX_MIDASM_AT(WobbleAngle, 0x823E7460, before, f7, f13);
// How long enemies wait, chase or keep an attack up, 40 to 600 ticks at a time
REX_MIDASM_AT(HoldCountdown, 0x82249154, before, r10);
REX_MIDASM_AT(HoldCountdown, 0x82249408, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x822496D8, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8224EABC, before, r10);
REX_MIDASM_AT(HoldCountdown, 0x8224EB24, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8224ED20, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8224F000, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x82251174, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x822539E8, before, r10);
REX_MIDASM_AT(HoldCountdown, 0x82253B24, before, r9);
REX_MIDASM_AT(HoldCountdown, 0x82253D28, before, r10);
REX_MIDASM_AT(HoldCountdown, 0x82253E08, before, r8);
REX_MIDASM_AT(HoldCountdown, 0x82253F74, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x82253FE0, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x822635B4, before, r10);
REX_MIDASM_AT(HoldCountdown, 0x8226361C, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x82263B0C, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x82263B60, before, r9);
REX_MIDASM_AT(HoldCountdown, 0x82263BC4, before, r9);
REX_MIDASM_AT(HoldCountdown, 0x82263E2C, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x822640AC, before, r10);
REX_MIDASM_AT(HoldCountdown, 0x82264268, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x82264480, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x82266C28, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x82266C80, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8226E56C, before, r10);
REX_MIDASM_AT(HoldCountdown, 0x8226E5D4, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8226E74C, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8226E7C0, before, r10);
REX_MIDASM_AT(HoldCountdown, 0x8226E9DC, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8226EB00, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8226EC8C, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8226EFA4, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8226FE78, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x82222598, before, r10);  // how long a new path point has to hold
REX_MIDASM_AT(HoldCountdown, 0x82222BDC, before, r11);
REX_MIDASM_AT(HoldCounter, 0x82222BA0, before, r11);
REX_MIDASM_AT(HoldCounter, 0x82222C50, before, r11);
REX_MIDASM_AT(HoldCounter, 0x8222253C, before, r10);
REX_MIDASM_AT(HoldCountdown, 0x821CF184, before, r8);   // the dead dissolving
REX_MIDASM_AT(HoldCountdown, 0x821DF7CC, before, r11);  // and sinking
REX_MIDASM_AT(HoldCountdown, 0x8227D184, before, r11);
REX_MIDASM_AT(HoldCountdown, 0x8229166C, before, r11);  // camera
REX_MIDASM_AT(HoldCountdown, 0x82294ED0, before, r11);  // camera
REX_MIDASM_AT(HoldCountdown, 0x82294EE4, before, r11);
REX_MIDASM_AT(HoldCounter, 0x8236159C, before, r11);    // radar pulse
REX_MIDASM_AT(HoldCounter, 0x82298A20, before, r10);    // light pulse and pattern
REX_MIDASM_AT(HoldCounter, 0x82298A48, before, r10);
REX_MIDASM_AT(ShareOfFrame, 0x822FAEFC, before, f29);   // enemies turning their heads
REX_MIDASM_AT(ShareOfFrame, 0x82233450, before, f31);   // an enemy's timer
REX_MIDASM_AT(ShareOfFrame, 0x822647B4, before, f0);    // an enemy's animation, two frames a tick
REX_MIDASM_AT(ShareOfFrame, 0x822647E4, before, f31);
REX_MIDASM_AT(ShareOfFrame, 0x822648F8, before, f0);
REX_MIDASM_AT(ShareOfFrame, 0x82264928, before, f31);
REX_MIDASM_AT(ShareOfFrame, 0x82264ACC, before, f30);
REX_MIDASM_AT(ShareOfFrame, 0x821DF824, before, f31);   // the dead sinking
REX_MIDASM_AT(ShareOfFrame, 0x8227D1DC, before, f31);
REX_MIDASM_AT(ShareOfFrame, 0x822C70C0, before, f13);   // chapter 19's moving light
REX_MIDASM_AT(ShareOfFrame, 0x822C70D8, before, f8);
REX_MIDASM_AT(ShareOfFrame, 0x822C70E0, before, f7);
REX_MIDASM_AT(ShareOfFrame, 0x822C70E4, before, f5);
REX_MIDASM_AT(ShareOfFrame, 0x82286494, before, f0);    // sound fading in and out
REX_MIDASM_AT(ShareOfFrame, 0x822864D4, before, f0);
REX_MIDASM_AT(ShareOfFrame, 0x822BDAD8, before, f12);   // orbs falling and bobbing
REX_MIDASM_AT(ShareOfFrame, 0x822BDB38, before, f0);
REX_MIDASM_AT(ShareOfFrame, 0x822BC64C, before, f12);
REX_MIDASM_AT(ShareOfFrame, 0x822C0B8C, before, f12);
REX_MIDASM_AT(ShareOfFrame, 0x822BD000, before, f12);
REX_MIDASM_AT(ShareOfFrame, 0x822BBC2C, before, f12);
REX_MIDASM_AT(ShareOfFrame, 0x822C026C, before, f12);
REX_MIDASM_AT(ShareOfFrame, 0x822BC6B4, before, f0);
REX_MIDASM_AT(ShareOfFrame, 0x822C0BF4, before, f0);
REX_MIDASM_AT(ShareOfFrame, 0x822BD060, before, f0);
REX_MIDASM_AT(ShareOfFrame, 0x822BBC94, before, f0);
REX_MIDASM_AT(ShareOfFrame, 0x822C02D0, before, f0);

// Sword trails (sub_8219C908) keep one sample a frame: add one, and shrink a finished trail, on whole
// 60ths, and in between only move the newest one along with the blade.
REX_MIDASM_HOOK(TrailTime, (PPCRegister& r7)) { if (!FrameWhole()) ++r7.s64; }
REX_MIDASM_HOOK(TrailGrow, (PPCRegister& r11)) { if (!FrameWhole() && r11.s32 > 0) --r11.s64; }
REX_MIDASM_HOOK(TrailShift, (PPCRegister& r11)) { if (!FrameWhole()) r11.s64 = 1; }
REX_MIDASM_HOOK(TrailShrink, (PPCRegister& r11)) { if (!FrameWhole()) r11.s64 = 0; }
REX_MIDASM_AT(TrailTime, 0x8219C9A4, before, r7);
REX_MIDASM_AT(TrailGrow, 0x8219C9B0, before, r11);
REX_MIDASM_AT(TrailShift, 0x8219C9E8, before, r11);
REX_MIDASM_AT(TrailShrink, 0x8219CC80, before, r11);

// Hair (sub_822AB6E0) and cloth (sub_822ACB80) move their points by a velocity a frame (+16), damped
// at the start and the end, with wind and gravity added on. Keep that velocity as one a 60th: shared
// out at the start, wind and gravity by the square of the share, and made whole again at the end.
REX_MIDASM_HOOK(ClothDamp, (PPCRegister& f)) {
  if (const float s = FrameShare(); s < 1) f.f64 = static_cast<float>(std::pow(f.f64, s) * s);
}
REX_MIDASM_HOOK(ClothForce, (PPCVRegister& v)) {
  if (const float s = FrameShare(); s < 1) for (float& f : v.f32) f *= s * s;
}
REX_MIDASM_HOOK(ClothKeep, (PPCVRegister& v)) {
  if (const float s = FrameShare(); s < 1) for (float& f : v.f32) f = std::pow(f, s) / s;
}
// The points that touched something skip that end.
REX_MIDASM_HOOK(ClothTouched, (void* point, PPCRegister& touched)) {
  const float s = FrameShare();
  if (s == 1 || touched.u32 == 0) return;
  u8* velocity = static_cast<u8*>(point) + 16;
  for (int i = 0; i < 12; i += 4) {
    const u32 bits = LoadGuest32(velocity, i);
    float f;
    std::memcpy(&f, &bits, 4);
    StoreGuestF32(velocity + i, f / s);
  }
}
REX_MIDASM_AT(ClothDamp, 0x822AB79C, before, f13);
REX_MIDASM_AT(ClothDamp, 0x822AB7F0, before, f8);
REX_MIDASM_AT(ClothDamp, 0x822AB814, before, f0);
REX_MIDASM_AT(ClothForce, 0x822AB834, before, v59);
REX_MIDASM_AT(ClothForce, 0x822AB854, before, v10);
REX_MIDASM_AT(ClothTouched, 0x822ABB7C, before, r10, r6);
REX_MIDASM_AT(ClothKeep, 0x822ABBAC, before, v40);
REX_MIDASM_AT(ClothDamp, 0x822ACC60, before, f13);
REX_MIDASM_AT(ClothDamp, 0x822ACCB4, before, f9);
REX_MIDASM_AT(ClothDamp, 0x822ACCD8, before, f3);
REX_MIDASM_AT(ClothForce, 0x822ACCFC, before, v56);
REX_MIDASM_AT(ClothForce, 0x822ACD00, before, v58);
REX_MIDASM_AT(ClothDamp, 0x822ACD58, before, f11);
REX_MIDASM_AT(ClothDamp, 0x822ACD84, before, f8);
REX_MIDASM_AT(ClothDamp, 0x822ACDA4, before, f5);
REX_MIDASM_AT(ClothForce, 0x822ACDC0, before, v46);
REX_MIDASM_AT(ClothTouched, 0x822AD6BC, before, r9, r5);
REX_MIDASM_AT(ClothKeep, 0x822AD6EC, before, v49);
REX_MIDASM_AT(ClothTouched, 0x822AD71C, before, r9, r4);
REX_MIDASM_AT(ClothKeep, 0x822AD754, before, v41);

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

// Proportional text. The font (font.bin) is a full-width Japanese font: Latin letters sit centered
// in 32-texel cells and every character advances a whole cell, so "title" reads "t i t l e". Draw
// each glyph from its ink's left edge and advance by its ink width plus kTextGap instead.
// Digits keep one width so counters don't jitter. Characters outside the table (kana, kanji,
// symbols) keep the cell. Ink columns measured from font.bin's alpha at > 48/255.
namespace {
using onechanbara::Ink;
constexpr Ink kInk[] = {  // characters 33..255
    {14, 19}, {1, 12}, {3, 27}, {7, 23}, {0, 0}, {5, 28}, {12, 22}, {20, 29}, {2, 11}, {6, 24}, {4, 28}, {4, 9},
    {4, 30}, {6, 11}, {3, 31}, {7, 25}, {7, 25}, {7, 25}, {7, 25}, {7, 25}, {7, 25}, {7, 25}, {7, 25}, {7, 25},
    {7, 25}, {14, 18}, {14, 18}, {4, 27}, {3, 27}, {4, 27}, {7, 26}, {3, 29}, {6, 25}, {8, 24}, {7, 25}, {9, 27},
    {11, 26}, {10, 24}, {7, 26}, {8, 25}, {14, 17}, {8, 22}, {10, 27}, {9, 24}, {5, 28}, {7, 25}, {7, 28}, {10, 26},
    {7, 28}, {9, 25}, {8, 24}, {7, 24}, {8, 25}, {6, 25}, {2, 30}, {7, 25}, {7, 24}, {7, 24}, {21, 31}, {6, 26},
    {2, 11}, {10, 23}, {1, 31}, {0, 0}, {8, 23}, {9, 24}, {10, 24}, {9, 24}, {9, 24}, {11, 21}, {8, 23}, {10, 24},
    {13, 17}, {9, 17}, {12, 24}, {15, 18}, {5, 27}, {9, 23}, {8, 24}, {9, 23}, {9, 24}, {14, 22}, {9, 22}, {9, 19},
    {9, 22}, {8, 22}, {3, 27}, {9, 22}, {7, 22}, {8, 21}, {19, 26}, {16, 18}, {5, 12}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {2, 30}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {4, 28}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
    {0, 0}, {0, 0}, {0, 0}, {7, 27}, {0, 0}, {7, 27}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {8, 26}, {10, 25},
    {9, 24}, {10, 25}, {9, 24}, {0, 0}, {0, 0}, {12, 22}, {12, 20}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {6, 26},
    {0, 0}, {0, 0}, {0, 0}, {0, 0}, {8, 25}, {0, 0}, {7, 24}, {7, 24}, {0, 0}, {0, 0}, {0, 0}, {8, 23},
    {0, 0}, {8, 23}, {0, 0}, {7, 24}, {0, 0}, {0, 0}, {8, 23}, {8, 23}, {8, 23}, {8, 23}, {8, 23}, {0, 0},
    {0, 0}, {10, 21}, {11, 20}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {9, 25}, {0, 0}, {8, 25}, {0, 0}, {0, 0},
    {9, 23}, {0, 0}, {9, 23}, {9, 23}, {0, 0}, {0, 0}, {0, 0},
};
static_assert(std::size(kInk) == 256 - 33);
constexpr double kTextGap = 5;     // texels between glyphs
constexpr double kTextSpace = 10;  // space advance in texels (the game uses half a cell, 16)

const Ink* InkOf(u32 ch) {
  if (const auto* added = onechanbara::FindAddedLetter(ch)) return added->ink.right ? &added->ink : nullptr;
  if (ch < 33 || ch > 255 || kInk[ch - 33].right == 0) return nullptr;
  return &kInk[ch - 33];
}
bool IsSpace(u32 ch) { return ch == 0x20 || ch == 0x3000; }
u32 CharAt(const void* p) {  // guest strings are big-endian UTF-16
  auto b = static_cast<const u8*>(p);
  return u32(b[0]) << 8 | b[1];
}
// Change of a fixed advance (32 texels for a glyph, 16 for a space) to the proportional one.
double AdvanceDelta(u32 ch) {
  if (IsSpace(ch)) return kTextSpace - 16;
  if (const Ink* ink = InkOf(ch)) return ink->right - ink->left + kTextGap - 32;
  return 0;
}
void AddF32(PPCRegister& f, double d) { f.f64 = f32(f.f64 + d); }
// Many screens pass a negative spacing that tightened the full-width cells; on top of proportional
// widths it overlaps letters and swallows spaces, so drop it for the characters resized here.
double UndoTightening(u32 ch, double spacing) {
  return (IsSpace(ch) || InkOf(ch)) ? -std::min(spacing, 0.0) : 0;
}
}  // namespace

// sub_823F0E10, the per-character drawer most UI text goes through (pen f31, texel scale f22,
// spacing f28). Loop top: move the pen back by the glyph's left bearing before it is drawn.
namespace onechanbara {
PortSettings& Settings() {
  static PortSettings settings;
  return settings;
}
namespace {
std::atomic<bool> proportional_text{true};  // per glyph, so a plain load
std::atomic<float> fov_scale{1};
std::atomic<float> camera_speed{1};
std::atomic<bool> wide_camera_range{false};
std::atomic<bool> camera_pull_in{true};
std::atomic<float> mouse_sensitivity{1};
}  // namespace
rex::Result<void> RegisterSettings(rex::SettingsRegistry& registry) {
  if (auto r = registry.Register(Settings()); !r) return r;
  static auto bound = Settings().proportional_text.Bind([](const bool& on) { proportional_text = on; });
  static auto fov = Settings().fov_scale.Bind(
      [](const i32& percent) { fov_scale = std::clamp(percent, 50, 150) / 100.0f; });
  static auto rate = Settings().frame_rate.Bind(
      [](const i32& fps) { frame_rate = std::clamp(fps, 60, 144); });
  static auto turn = Settings().camera_speed.Bind(
      [](const i32& percent) { camera_speed = std::clamp(percent, 50, 200) / 100.0f; });
  static auto wide = Settings().wide_camera_range.Bind([](const bool& on) { wide_camera_range = on; });
  static auto pull = Settings().camera_pull_in.Bind([](const bool& on) { camera_pull_in = on; });
  static auto mouse = Settings().mouse_sensitivity.Bind(
      [](const i32& percent) { mouse_sensitivity = std::clamp(percent, 10, 400) / 100.0f; });
  return {};
}
}  // namespace onechanbara

// onechanbara.proportional_text off: the console's even spacing.
REX_MIDASM_HOOK(TextInkStart, (PPCContext& c, void* r30)) {
  if (!onechanbara::proportional_text) return;
  if (const Ink* ink = InkOf(CharAt(r30))) AddF32(c.f31, -c.f22.f64 * ink->left);
}
REX_MIDASM_AT(TextInkStart, 0x823F0F18, before, ctx, r30);

// After the fixed advance (32 * f22 + f28): undo the bearing shift and swap in the ink width.
REX_MIDASM_HOOK(TextInkAdvance, (PPCContext& c, void* r30)) {
  if (!onechanbara::proportional_text) return;
  const u32 ch = CharAt(r30);
  AddF32(c.f31, UndoTightening(ch, c.f28.f64));
  if (const Ink* ink = InkOf(ch))
    AddF32(c.f31, c.f22.f64 * (ink->right + kTextGap - 32));
  else if (IsSpace(ch))
    AddF32(c.f31, c.f22.f64 * kTextSpace - c.f21.f64 * 32);  // f21: the space's half scale
}
REX_MIDASM_AT(TextInkAdvance, 0x823F0FCC, before, ctx, r30);

// sub_823F0D60 measures for sub_823F0E10's alignment (char r3, per-character advance f8, scale
// f10, spacing f3): keep centered and right-aligned text where it was.
REX_MIDASM_HOOK(TextInkMeasure, (PPCContext& c, void* r3)) {
  if (!onechanbara::proportional_text) return;
  const u32 ch = CharAt(r3);
  AddF32(c.f8, c.f10.f64 * AdvanceDelta(ch) + UndoTightening(ch, c.f3.f64));
}
REX_MIDASM_AT(TextInkMeasure, 0x823F0DD4, before, ctx, r3);

// Story dialog typewriter (sub_82221D80) draws one character at a time through sub_823F0E10 and
// advances its own pen f30 by a fixed f23 (a cell) or f26 (a space) per character (r11); both of
// its loops join here after the advance.
REX_MIDASM_HOOK(DialogInkAdvance, (PPCContext& c, u32 r11)) {
  if (!onechanbara::proportional_text) return;
  if (IsSpace(r11))
    AddF32(c.f30, c.f26.f64 * AdvanceDelta(r11) / 16);
  else
    AddF32(c.f30, c.f23.f64 * AdvanceDelta(r11) / 32);
}
REX_MIDASM_AT(DialogInkAdvance, 0x8222207C, before, ctx, r11);
REX_MIDASM_AT(DialogInkAdvance, 0x82222188, before, ctx, r11);

// Boot storage prompt: the title flow (sub_823C8758, mode 6, state 4) shows "Please select a
// storage device" and waits for A, then sets a "prompt shown" flag (byte r28) that makes later
// passes go straight on to the device selector. Set the flag before the check, so the first pass
// skips the prompt too. There is one storage device on PC, so the prompt has nothing to choose.
REX_MIDASM_HOOK(SkipStoragePrompt, (PPCRegister& r11, void* r28)) {
  *static_cast<u8*>(r28) = 1;
  r11.u64 = 1;
}
REX_MIDASM_AT(SkipStoragePrompt, 0x823C8A7C, before, r11, r28);

// DLC check (sub_82297208, behind "Checking downloadable content" in the costume model view and the
// boot load) scans every content package, one async step per frame, about 2.4 s, then frees the
// scan (sub_82362130) so the next check scans again: the console's content could change between
// checks. Installed content doesn't change while the game runs here, so keep the scan; the scanner
// (sub_82362938) then answers later checks from it at once. A sign-out still frees it.
REX_MIDASM_BRANCH(KeepDlcScan, (PPCContext&)) { return true; }
REX_MIDASM_AT(KeepDlcScan, 0x82297958, before, 0x8229795C, ctx);

namespace {
// Guest memory from any register that holds a guest address and its host translation.
const u8* GuestBase(const void* host, u32 guest) { return static_cast<const u8*>(host) - guest; }
constexpr u32 kDlcScanner = 0x87EC0DA0;  // sub_82362938's state: +0 step, +48 kept scan
}  // namespace

// With the scan kept, the costume screen's "Checking downloadable content" box (sub_8236BAF0)
// opens and closes the next frame. Don't open it when the answer is already there.
REX_MIDASM_BRANCH(SkipInstantDlcBox, (PPCContext& c, void* r29)) {
  const u8* base = GuestBase(r29, c.r29.u32);
  return LoadGuest32(base, kDlcScanner) == 0 && LoadGuest32(base, kDlcScanner + 48) != 0;
}
REX_MIDASM_AT(SkipInstantDlcBox, 0x8236BCC4, before, 0x8236BCC8, ctx, r29);

// The save flow's message box (sub_823C9DB0: message r4, "box shown" flag r11 = byte 1412 of the
// screen r31, box at r31 + 64) opens on the first message and stays up between messages. With the
// storage prompt skipped the boot showed it empty while the device was picked and the save loaded.
// Never open it for the skipped prompt (message 32), and close it at once when it has no message,
// as the box's own close animation ends (state 2, alpha 0, closed); clearing the flag lets a later
// message, such as a load error, open it again.
REX_MIDASM_HOOK(TidySaveBox, (PPCContext& c, void* r31)) {
  if (c.r4.s32 == 32) c.r4.s64 = 0;
  if (c.r4.s32 > 0 || c.r11.u32 != 1) return;
  u8* screen = static_cast<u8*>(r31);
  u8* box = screen + 64;
  std::memset(box, 0, 4);  // state
  box[3] = 2;
  std::memset(box + 44, 0, 4);  // alpha 0.0f
  box[1344] = 0;                // close requested
  box[1345] = 1;                // closed
  screen[1412] = 0;
  c.r11.u64 = 0;
}
REX_MIDASM_AT(TidySaveBox, 0x823C9DDC, before, ctx, r31);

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

// Black screen at the start of a movie: sub_82630BB8 takes the graphics lock and then the lock of the
// loading screen's thread, which holds its own lock while it draws and takes the graphics lock for
// that (sub_82621908). When the movie started between those two, both waited forever. Take the
// loading screen's lock first here too; it is recursive, and the thread can't draw during the movie
// anyway. No other function of the game takes these in the wrong order.
REX_MIDASM_HOOK(MovieLockFirst, (PPCContext& c, u8* r13_host)) {
  sub_82621A98(c, r13_host - c.r13.u32);
}
REX_MIDASM_AT(MovieLockFirst, 0x82630BE4, before, ctx, r13);
REX_MIDASM_HOOK(MovieUnlock, (PPCContext& c, u8* r13_host)) {
  sub_82621AA8(c, r13_host - c.r13.u32);
}
REX_MIDASM_AT(MovieUnlock, 0x82630DB4, before, ctx, r13);

// onechanbara.skip_intro: the front end (sub_8236F460, r30) starts at screen 1 of 1 legal text, 2 D3
// logo, 3 Tamsoft logo, 4 warning, 5 title. Start it at the title instead. Its state at +44 goes to 2
// after the D3 logo, which loads the menus in the background; without the logos that starts here. START
// before they are ready shows the game's own wait screen, as when skipping the logos by hand.
REX_MIDASM_HOOK(SkipLogos, (void* r30)) {
  if (!onechanbara::Settings().skip_intro.Get()) return;
  u8* front = static_cast<u8*>(r30);  // big-endian words: the low byte is the last
  front[3] = 5;
  if (front[47] == 1) front[47] = 2;
}
REX_MIDASM_AT(SkipLogos, 0x8236F634, before, r30);
// The title screen (sub_82379DC0) opens the movie after 900 frames without a button.
REX_MIDASM_HOOK(SkipOpeningMovie, (PPCRegister& r11)) {
  if (onechanbara::Settings().skip_intro.Get()) r11.u64 = 0;
}
REX_MIDASM_AT(SkipOpeningMovie, 0x8237A0E0, before, r11);

// QUIT on the mode select menu (sub_82377628 input, sub_82377C38 update, sub_82378048 draw; the
// screen object is r31). The menu has eight rows, STORY to OPTIONS, each a 512x64 cell of the word
// textures 11 (silver) and 12 (orange, selected), drawn at y = 80 + 72 * row in 720p space; the
// textures have no room for a ninth word, so QUIT is cut letter by letter from QUEST and VIEW
// (outline and glow included) into a free area of texture 10, when the menu archive loads. The game
// still sees eight rows: with QUIT selected its cursor stays on OPTIONS and the hooks draw row 8.
// A on QUIT shows the game's own "Are you sure you want to quit?" box; Yes closes the game the way
// closing the window does. If the letters or the free area aren't where expected (another
// language's archive), the menu stays as it was.
namespace quit_menu {
constexpr u32 kState = 8, kTexHolder = 12, kTarget = 1080, kCursor = 1084, kItems = 1088;
constexpr u32 kSlotStride = 824;  // texture slot i of the holder: holder + (i + 3) * 824
constexpr u32 kPopup = 0x87ED4750;
constexpr u32 kSoundMove = 0x810008, kSoundOk = 0x810002;
constexpr u32 kMsgQuit = 7;  // "Are you sure you want to quit? Any unsaved progress will be lost."
constexpr int kTex = 512, kCellH = 64, kCellW = 197, kCellX = 310, kSilverY = 97, kOrangeY = 166;
// Nine rows fill y 80..720 against the bottom edge; the whole menu moves up to centre them.
constexpr float kShiftY = 40;
constexpr float kRowY = 80 + 72 * 8 - kShiftY;
// QUIT's cell on the row: rows span x 384..896 (the 512-px texture row), cut in 8-px slash pieces;
// the cell starts on a piece edge, 2.5 px right of centre.
constexpr int kGridX = 160;
constexpr double kRowX = 384 + kGridX;
constexpr u32 kPieces = 42480;

std::atomic<bool> ready;  // set on the texture loader's thread
bool selected, pending, drawing;

u8* Base(void* host, u32 guest) { return static_cast<u8*>(host) - guest; }
u32 Load32(const u8* base, u32 a) { return LoadGuest32(base, a); }
void Store32(u8* base, u32 a, u32 v) {
  u8* p = base + a;
  p[0] = u8(v >> 24), p[1] = u8(v >> 16), p[2] = u8(v >> 8), p[3] = u8(v);
}
float LoadF32(const u8* base, u32 a) {
  const u32 v = Load32(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
void StoreF32(u8* base, u32 a, float f) {
  u32 v;
  std::memcpy(&v, &f, 4);
  Store32(base, a, v);
}

// Calls a recompiled function from a hook, with stack room the caller's frame doesn't use.
void Call(PPCContext& c, u8* base, void (*fn)(PPCContext&, u8*)) {
  c.r1.u64 -= 0x200;
  fn(c, base);
  c.r1.u64 += 0x200;
}

// A 512x512 32-bit TGA from the archive; pixels B, G, R, A.
struct Tga {
  u8* px = nullptr;
  bool top_down = false;
  u8* At(int x, int y) const { return px + ((top_down ? y : kTex - 1 - y) * kTex + x) * 4; }
};
bool OpenTga(u8* p, u32 size, Tga& t) {
  if (size < 18u + kTex * kTex * 4 || p[2] != 2 || p[16] != 32) return false;
  if ((p[12] | p[13] << 8) != kTex || (p[14] | p[15] << 8) != kTex) return false;
  t.px = p + 18 + p[0];
  t.top_down = p[17] & 0x20;
  return true;
}

// One letter of a word row: its pixels (label mask over the row's 64-px cell), its columns and the
// columns of its solid fill, which set the spacing.
struct Letter {
  int cell_y, x0, x1, fill0, fill1, dy;
  std::vector<u8> mask;  // (x1 - x0) * kCellH
  std::vector<int> left, right;  // per cell row, the solid fill's first and last column, or -1
};

// The closest the solid fills of two letters come on any row, b placed `offset` px right of a
// (positions relative to each letter's x0).
int FillGap(const Letter& a, const Letter& b, int offset) {
  int gap = INT_MAX;
  for (int y = 0; y < kCellH; ++y) {
    const int ya = y - a.dy, yb = y - b.dy;
    if (ya < 0 || ya >= kCellH || yb < 0 || yb >= kCellH) continue;
    if (a.right[ya] < 0 || b.left[yb] < 0) continue;
    gap = std::min(gap, offset + b.left[yb] - a.right[ya]);
  }
  return gap;
}

// Splits a word row into letters: seeds on each letter's solid fill, grown over its outline and
// glow (breadth first, so neighbours split where their glows meet). Returns false unless the row
// has `count` letters.
bool SplitWord(const Tga& t, int cell_y, int count, std::vector<Letter>& out) {
  std::vector<int> label(kTex * kCellH, 0);
  std::vector<bool> fill_col(kTex, false);
  for (int y = 0; y < kCellH; ++y)
    for (int x = 0; x < kTex; ++x) {
      const u8* p = t.At(x, cell_y + y);
      if (p[3] > 250 && (p[0] + p[1] + p[2]) > 180) fill_col[x] = true;
    }
  std::vector<std::pair<int, int>> runs;
  for (int x = 0; x < kTex;) {
    if (!fill_col[x]) { ++x; continue; }
    const int s = x;
    while (x < kTex && fill_col[x]) ++x;
    if (x - s > 4) runs.emplace_back(s, x);
  }
  if (static_cast<int>(runs.size()) != count) return false;
  std::vector<int> queue;
  for (int i = 0; i < count; ++i)
    for (int y = 0; y < kCellH; ++y)
      for (int x = runs[i].first; x < runs[i].second; ++x) {
        const u8* p = t.At(x, cell_y + y);
        if (p[3] > 250 && (p[0] + p[1] + p[2]) > 180) {
          label[y * kTex + x] = i + 1;
          queue.push_back(y * kTex + x);
        }
      }
  for (size_t q = 0; q < queue.size(); ++q) {
    const int at = queue[q], x = at % kTex, y = at / kTex;
    const int next[4][2] = {{x + 1, y}, {x - 1, y}, {x, y + 1}, {x, y - 1}};
    for (const auto& n : next) {
      if (n[0] < 0 || n[0] >= kTex || n[1] < 0 || n[1] >= kCellH) continue;
      const int to = n[1] * kTex + n[0];
      if (label[to] || t.At(n[0], cell_y + n[1])[3] == 0) continue;
      label[to] = label[at];
      queue.push_back(to);
    }
  }
  out.clear();
  for (int i = 0; i < count; ++i) {
    Letter l{cell_y, kTex, 0, runs[i].first, runs[i].second, 0, {}};
    for (int at = 0; at < kTex * kCellH; ++at)
      if (label[at] == i + 1) l.x0 = std::min(l.x0, at % kTex), l.x1 = std::max(l.x1, at % kTex + 1);
    l.mask.assign((l.x1 - l.x0) * kCellH, 0);
    l.left.assign(kCellH, -1);
    l.right.assign(kCellH, -1);
    for (int y = 0; y < kCellH; ++y)
      for (int x = l.x0; x < l.x1; ++x) {
        if (label[y * kTex + x] != i + 1) continue;
        l.mask[y * (l.x1 - l.x0) + x - l.x0] = 1;
        const u8* p = t.At(x, cell_y + y);
        if (p[3] > 250 && (p[0] + p[1] + p[2]) > 180) {
          if (l.left[y] < 0) l.left[y] = x - l.x0;
          l.right[y] = x - l.x0;
        }
      }
    out.push_back(std::move(l));
  }
  return true;
}

// Builds QUIT (Q, U, T from QUEST, I from VIEW) in a cell of texture 10 from one word texture.
void Paint(const Tga& words, const Tga& dest, int dest_y, const std::vector<const Letter*>& letters,
           const std::vector<int>& pos) {
  for (size_t k = 0; k < letters.size(); ++k) {
    const Letter& l = *letters[k];
    const int w = l.x1 - l.x0;
    for (int y = 0; y < kCellH; ++y)
      for (int x = 0; x < w; ++x) {
        const int ty = y + l.dy;
        if (!l.mask[y * w + x] || ty < 0 || ty >= kCellH) continue;
        const u8* s = words.At(l.x0 + x, l.cell_y + y);
        u8* d = dest.At(kCellX + pos[k] + x, dest_y + ty);
        const float sa = s[3] / 255.f, da = d[3] / 255.f, oa = sa + da * (1 - sa);
        if (oa <= 0) continue;
        for (int ch = 0; ch < 3; ++ch) d[ch] = u8(std::lround((s[ch] * sa + d[ch] * da * (1 - sa)) / oa));
        d[3] = u8(std::lround(oa * 255));
      }
  }
}

bool BuildArt(u8* tex10, u32 size10, u8* tex11, u32 size11, u8* tex12, u32 size12) {
  Tga splash, silver, orange;
  if (!OpenTga(tex10, size10, splash) || !OpenTga(tex11, size11, silver) || !OpenTga(tex12, size12, orange))
    return false;
  std::vector<Letter> quest, view;
  if (!SplitWord(silver, 256, 5, quest) || !SplitWord(silver, 384, 4, view)) return false;
  view[1].dy = -1;  // VIEW's row sits 1 px lower in its cell than QUEST's
  const std::vector<const Letter*> quit = {&quest[0], &quest[1], &view[1], &quest[4]};
  // Space the letters as QUEST is: the closest their fills come on any row (the letters slant, so
  // whole columns would let T's bar run into the I). Tighter if the cell is too narrow.
  int target = 0;
  for (int k = 0; k + 1 < 5; ++k)
    target += FillGap(quest[k], quest[k + 1], quest[k + 1].x0 - quest[k].x0);
  target /= 4;
  std::vector<int> pos;
  int width = 0;
  for (; target >= 0; --target) {
    pos.assign(1, 0);
    width = quit[0]->x1 - quit[0]->x0;
    for (size_t k = 1; k < quit.size(); ++k) {
      int p = pos.back() - (quit[k]->x1 - quit[k]->x0);
      while (FillGap(*quit[k - 1], *quit[k], p - pos.back()) < target) ++p;
      pos.push_back(p);
      width = std::max(width, p + quit[k]->x1 - quit[k]->x0);
    }
    if (width <= kCellW - 2) break;
  }
  if (target < 0) return false;
  REXLOG_INFO("Mode select: QUIT letters {} px apart", target);
  for (int& p : pos) p += (kCellW - width) / 2;
  for (const int y0 : {kSilverY, kOrangeY}) {  // the cells and a 2 px border must be empty
    for (int y = y0 - 2; y < y0 + kCellH + 2; ++y)
      for (int x = kCellX - 2; x < kCellX + kCellW + 2; ++x)
        if (splash.At(x, y)[3] != 0) return false;
  }
  Paint(silver, splash, kSilverY, quit, pos);
  Paint(orange, splash, kOrangeY, quit, pos);
  return true;
}
}  // namespace quit_menu

namespace quit_menu {
// Archive entry k at archive + BE32(archive + 8k), size at + 4. Add the QUIT letters as texture
// 10 is created; other archives fail BuildArt's checks.
void BuildFromArchive(u8* base, u32 archive) {
  for (u32 k = 0; k <= 12; ++k)
    if (Load32(base, archive + 8 * k) == 0xFFFFFFFF) return;  // fewer than 13 entries
  auto data = [&](u32 k) { return base + archive + Load32(base, archive + 8 * k); };
  auto size = [&](u32 k) { return Load32(base, archive + 8 * k + 4); };
  const bool ok = BuildArt(data(10), size(10), data(11), size(11), data(12), size(12));
  ready = ok;
  if (!ok) REXLOG_WARN("Mode select: QUIT entry left out (menu art not as expected)");
}
}  // namespace quit_menu

// The menu archive's entries become textures in sub_822D1B28 (r31 entry, r30 -> archive), or on a
// worker thread, sub_8236C690 (r31 entry, r29 archive).
REX_MIDASM_HOOK(QuitBuildArt, (PPCContext& c, void* r30)) {
  if (c.r31.u32 != 10) return;
  u8* base = quit_menu::Base(r30, c.r30.u32);
  quit_menu::BuildFromArchive(base, LoadGuest32(base, c.r30.u32));
}
REX_MIDASM_AT(QuitBuildArt, 0x822D1C4C, before, ctx, r30);
REX_MIDASM_HOOK(QuitBuildArtAsync, (PPCContext& c, void* r29)) {
  if (c.r31.u32 == 10) quit_menu::BuildFromArchive(quit_menu::Base(r29, c.r29.u32), c.r29.u32);
}
REX_MIDASM_AT(QuitBuildArtAsync, 0x8236C6FC, before, ctx, r29);

namespace quit_menu {
// The selection's slash effect (screen + 42480: +0 texture slot, +4 pieces, +8 count) cuts the
// row's silver word into 8x8 pieces of texture 11 (piece +64..+76: UV rect, set by sub_82376710
// from the row). For QUIT, cut the silver QUIT cell of texture 10 instead.
u32 saved_pieces_tex;  // nonzero while the effect is on texture 10

void RestorePieces(u8* base, u32 screen) {
  if (!saved_pieces_tex) return;
  Store32(base, screen + kPieces, saved_pieces_tex);
  saved_pieces_tex = 0;
}

void QuitPieces(u8* base, u32 screen) {
  const u32 slot = screen + kPieces, holder = Load32(base, screen + kTexHolder);
  if (!saved_pieces_tex) saved_pieces_tex = Load32(base, slot);
  Store32(base, slot, holder + (10 + 3) * kSlotStride);
  const u32 pieces = Load32(base, slot + 4), count = Load32(base, slot + 8);
  for (u32 i = 0; i < count && i < 4096; ++i) {
    const u32 p = pieces + 80 * i;
    const int x = int(std::lround(LoadF32(base, p + 64) * kTex));  // across the 512-px row
    const int y = int(std::lround(LoadF32(base, p + 68) * kTex)) - 8 * kCellH;
    float u0 = float(kCellX + x - kGridX), u1 = u0 + 8, v0 = float(kSilverY + y), v1 = v0 + 8;
    if (x + 8 <= kGridX || x >= kGridX + kCellW || y < 0 || y >= kCellH) {  // an empty texel
      u0 = u1 = kCellX + kCellW + 1.5f;
      v0 = v1 = kSilverY + 8.5f;
    }
    StoreF32(base, p + 64, u0 / kTex);
    StoreF32(base, p + 68, v0 / kTex);
    StoreF32(base, p + 72, u1 / kTex);
    StoreF32(base, p + 76, v1 / kTex);
  }
}

// The selection animation for `row` (the blood splash and slash, sub_82376710) restarts on the
// cursor's item.
void Highlight(PPCContext& c, u8* base, u32 screen, u32 row) {
  Store32(base, screen + kItems + 16 * 7 + 8, 0);
  c.r3.u64 = screen;
  c.r4.u64 = row;
  Call(c, base, sub_82376710);
  if (row == 8) QuitPieces(base, screen);
  else RestorePieces(base, screen);
}
void Sound(PPCContext& c, u8* base, u32 id) {
  c.r3.u64 = id;
  Call(c, base, sub_82624D18);
}
}  // namespace quit_menu

// Entering the menu (state 0) starts on the game's own cursor.
REX_MIDASM_HOOK(QuitReset, (PPCContext& c, void* r31)) {
  using namespace quit_menu;
  RestorePieces(Base(r31, c.r31.u32), c.r31.u32);
  selected = pending = false;
}
REX_MIDASM_AT(QuitReset, 0x823776B4, before, ctx, r31);

// Up/Down (r10 repeat bits: 1 up, 2 down). QUIT follows OPTIONS and wraps to STORY.
REX_MIDASM_BRANCH(QuitNavigate, (PPCContext& c, void* r31)) {
  using namespace quit_menu;
  if (!ready) return false;
  const bool up = c.r10.u32 & 1, down = c.r10.u32 & 2;
  u8* base = Base(r31, c.r31.u32);
  const u32 screen = c.r31.u32;
  if (selected) {
    if (!up && !down) return false;
    selected = false;
    Sound(c, base, kSoundMove);
    if (up) {
      Highlight(c, base, screen, 7);  // back to OPTIONS
    } else {
      RestorePieces(base, screen);
      Store32(base, screen + kTarget, 0);  // on to STORY, the game's update animates it
    }
    return true;
  }
  const u32 target = Load32(base, screen + kTarget);
  if (!(up ? target == 0 : down && target == 7)) return false;
  Sound(c, base, kSoundMove);
  const u32 from = Load32(base, screen + kCursor);
  if (from != 7) {  // as sub_82377C38 does on a cursor change
    const u32 old_item = screen + kItems + 16 * from, item = screen + kItems + 16 * 7;
    if (base[old_item + 4] == 1) base[old_item + 4] = 0, Store32(base, old_item + 8, 0);
    if (base[item + 4] == 0) base[item + 4] = 1;
  }
  Store32(base, screen + kTarget, 7);
  Store32(base, screen + kCursor, 7);
  selected = true;
  Highlight(c, base, screen, 8);
  return true;
}
REX_MIDASM_AT(QuitNavigate, 0x823778BC, before, 0x823779F0, ctx, r31);

// A on QUIT: the quit box, in state 6 like B's "Return to the title screen" box.
REX_MIDASM_BRANCH(QuitConfirm, (PPCContext& c, void* r31)) {
  using namespace quit_menu;
  if (!ready || !selected || !(c.r30.u32 & 0x1000)) return false;
  u8* base = Base(r31, c.r31.u32);
  Sound(c, base, kSoundOk);
  Store32(base, c.r31.u32 + kState, 6);
  c.r3.u64 = kMsgQuit;
  Call(c, base, sub_823F0118);
  c.r4.u64 = c.r3.u64;
  c.r3.u64 = kPopup;
  c.f1.f64 = LoadF32(base, 0x82008FAC);
  c.f2.f64 = LoadF32(base, 0x82000BB0);
  c.f3.f64 = LoadF32(base, 0x82004458);
  c.f4.f64 = LoadF32(base, 0x82000BBC);
  Call(c, base, sub_823801A8);
  pending = true;
  return true;
}
REX_MIDASM_AT(QuitConfirm, 0x82377708, before, 0x823779F0, ctx, r31);

// The box closed (r28 box, +8 answer, 1 = Yes): quit, or back to the menu (state 2).
REX_MIDASM_BRANCH(QuitAnswer, (PPCContext& c, void* r28)) {
  using namespace quit_menu;
  if (!pending) return false;
  pending = false;
  if (Load32(Base(r28, c.r28.u32), c.r28.u32 + 8) == 1) rex::app::RequestShutdown(0);
  return true;
}
REX_MIDASM_AT(QuitAnswer, 0x82377EC8, before, 0x82377F14, ctx, r28);

// Selected QUIT: the game's selected-row drawing (sub_82376300, item r3: +0 row) as row 8, so the
// splash and the orange word land below OPTIONS; QuitOrangeWord swaps in QUIT's cell.
REX_MIDASM_BRANCH(QuitDrawSelected, (PPCContext& c, void* r3)) {
  using namespace quit_menu;
  if (!ready || !selected) return false;
  u8* base = Base(r3, c.r3.u32);
  const u32 item = c.r3.u32, row = Load32(base, item);
  Store32(base, item, 8);
  drawing = true;
  Call(c, base, sub_82376300);
  drawing = false;
  Store32(base, item, row);
  return true;
}
REX_MIDASM_AT(QuitDrawSelected, 0x82378088, before, 0x8237808C, ctx, r3);

// sub_82191370: f1 x centre, f2 y, f4..f7 texture pixel rect, texture at 124 of the caller's frame
// (r26 the holder).
REX_MIDASM_HOOK(QuitOrangeWord, (PPCContext& c, void* r26)) {
  using namespace quit_menu;
  c.f2.f64 -= kShiftY;
  if (!drawing) return;
  u8* base = Base(r26, c.r26.u32);
  const u32 orange = c.r26.u32 + (12 + 3) * kSlotStride, splash = c.r26.u32 + (10 + 3) * kSlotStride;
  for (const u32 frame : {c.r1.u32, c.r1.u32 + static_cast<u32>(rex::ppc::kRedZone)}) {
    if (Load32(base, frame + 124) != orange) continue;
    Store32(base, frame + 124, splash);
    c.f1.f64 += kRowX + kCellW / 2.0 - 640;  // centred on the silver cell
    c.f4.f64 = kCellX;
    c.f5.f64 = kOrangeY;
    c.f6.f64 = kCellX + kCellW;
    c.f7.f64 = kOrangeY + kCellH;
    return;
  }
}
REX_MIDASM_AT(QuitOrangeWord, 0x823766C0, before, ctx, r26);

// The rest of the menu's rows move up by kShiftY: the plain rows (row * 72 in f18), the selected
// row's blood splash (f2), its slash pieces (row offset f27) and the slash animation's row (f28).
// Rows 1 and 6 can also be drawn in another state from fixed tops and bottoms (f23/f22, f25/f24).
REX_MIDASM_HOOK(MenuRowsUp, (PPCRegister& f18)) { f18.f64 -= quit_menu::kShiftY; }
REX_MIDASM_AT(MenuRowsUp, 0x823781F4, before, f18);
REX_MIDASM_HOOK(MenuFixedRowsUp, (PPCContext& c)) {
  for (PPCRegister* f : {&c.f22, &c.f23, &c.f24, &c.f25}) f->f64 -= quit_menu::kShiftY;
}
REX_MIDASM_AT(MenuFixedRowsUp, 0x82378100, after, ctx);
REX_MIDASM_HOOK(MenuSplashUp, (PPCRegister& f2)) { f2.f64 -= quit_menu::kShiftY; }
REX_MIDASM_AT(MenuSplashUp, 0x823763E0, before, f2);
REX_MIDASM_HOOK(MenuPiecesUp, (PPCRegister& f27)) { f27.f64 -= quit_menu::kShiftY; }
REX_MIDASM_AT(MenuPiecesUp, 0x823764AC, after, f27);
REX_MIDASM_HOOK(MenuSlashUp, (PPCRegister& f28)) { f28.f64 -= quit_menu::kShiftY; }
REX_MIDASM_AT(MenuSlashUp, 0x82376784, after, f28);

// The row loop skips the cursor's row (drawn as selected); with QUIT selected, OPTIONS is a row.
REX_MIDASM_HOOK(QuitRowSkip, (PPCRegister& r11)) {
  if (quit_menu::ready && quit_menu::selected) r11.s64 = -1;
}
REX_MIDASM_AT(QuitRowSkip, 0x82378114, before, r11);

// QUIT as a plain row after the loop (sub_82191E58: f1..f4 screen rect, f5..f8 colour, f9 depth,
// r7 UV rect, r8 texture).
REX_MIDASM_HOOK(QuitDrawRow, (PPCContext& c, void* r31)) {
  using namespace quit_menu;
  if (!ready || selected) return;
  u8* base = Base(r31, c.r31.u32);
  const u32 holder = Load32(base, c.r31.u32 + kTexHolder);
  c.r1.u64 -= 0x200;
  const u32 uv = c.r1.u32 + 0x100;  // above the callee's frame
  StoreF32(base, uv, float(kCellX) / kTex);
  StoreF32(base, uv + 4, float(kSilverY) / kTex);
  StoreF32(base, uv + 8, float(kCellX + kCellW) / kTex);
  StoreF32(base, uv + 12, float(kSilverY + kCellH) / kTex);
  c.r3.u64 = holder + (10 + 3) * kSlotStride;  // the slot's texture, as the row loop does
  c.r4.u64 = 0;
  sub_82617908(c, base);
  c.r8.u64 = c.r3.u64;
  c.r7.u64 = uv;
  c.f1.f64 = kRowX;
  c.f2.f64 = kRowY;
  c.f3.f64 = kRowX + kCellW;
  c.f4.f64 = kRowY + kCellH;
  c.f5.f64 = c.f6.f64 = c.f7.f64 = c.f8.f64 = 1.0;
  c.f9.f64 = 0.0;
  sub_82191E58(c, base);
  c.r1.u64 += 0x200;
}
REX_MIDASM_AT(QuitDrawRow, 0x8237823C, before, ctx, r31);

// Messages (sub_823F0118: message id r3 -> the current language's string): "Xbox 360 console" and
// "your console" read "PC", as in the loading and saving boxes' "Please don't turn off your Xbox 360
// console." / "... your console." The strings are in
// read-only memory, so the result points to an edited copy, made once per string. ASCII or
// UTF-16BE.
REX_MIDASM_HOOK(MessagePc, (PPCContext& c, u8* r13_host)) {
  if (!c.r3.u32) return;
  static std::mutex lock;
  static std::unordered_map<u32, u32> copies;  // original -> edited copy, or itself if unchanged
  std::lock_guard guard(lock);
  if (auto it = copies.find(c.r3.u32); it != copies.end()) {
    c.r3.u64 = it->second;
    return;
  }
  u8* base = r13_host - c.r13.u32;
  const u8* p = base + c.r3.u32;
  const bool wide = p[0] == 0 && p[1] != 0;
  const size_t unit = wide ? 2 : 1;
  std::vector<u16> text;
  for (size_t i = 0; i < 4096; ++i) {
    const u16 ch = wide ? u16(p[i * 2] << 8 | p[i * 2 + 1]) : p[i];
    if (!ch) break;
    text.push_back(ch);
  }
  static constexpr std::string_view kRules[][2] = {{"Xbox 360 console", "PC"},
                                                    {"your console", "your PC"}};
  bool changed = false;
  for (const auto& [from_text, to_text] : kRules) {
    const std::vector<u16> from(from_text.begin(), from_text.end()), to(to_text.begin(), to_text.end());
    for (auto at = text.begin(); (at = std::search(at, text.end(), from.begin(), from.end())) != text.end();) {
      at = text.insert(text.erase(at, at + from.size()), to.begin(), to.end()) + to.size();
      changed = true;
    }
  }
  u32 result = c.r3.u32;
  if (changed) {
    const u32 bytes = u32((text.size() + 1) * unit);
    if (const u32 copy = REX_RUNTIME()->GetGuestHeap().SystemHeapAlloc(bytes)) {
      u8* d = base + copy;
      for (size_t i = 0; i <= text.size(); ++i) {
        const u16 ch = i < text.size() ? text[i] : 0;
        if (wide) d[i * 2] = u8(ch >> 8), d[i * 2 + 1] = u8(ch);
        else d[i] = u8(ch);
      }
      result = copy;
    }
  }
  copies.emplace(c.r3.u32, result);
  c.r3.u64 = result;
}
REX_MIDASM_AT(MessagePc, 0x823F0148, before, ctx, r13);

// Letters a translation added to the font (translation.h): sub_8262DA50 turns a character (r4) into a font
// cell, and takes a Shift-JIS code as it is.
REX_MIDASM_HOOK(AddedLetterCell, (PPCRegister& r4)) {
  if (const auto* added = onechanbara::FindAddedLetter(r4.u32 & 0xFFFF)) r4.u64 = added->code;
}
REX_MIDASM_AT(AddedLetterCell, 0x8262DA50, before, r4);

// The picture fonts of the menus: sub_822C51F8 and sub_822C5690 turn a character (r3) into a picture, and
// leave a gap for one they don't have.
REX_MIDASM_HOOK(MenuFontLetter, (PPCRegister& r3)) { r3.u64 = onechanbara::MenuLetter(r3.u32 & 0xFFFF); }
REX_MIDASM_AT(MenuFontLetter, 0x822C51F8, before, r3);
REX_MIDASM_AT(MenuFontLetter, 0x822C5690, before, r3);

// Field of view: sub_8261A158 builds every camera's projection matrix (vertical FOV f1, aspect f2,
// near f3, far f4). The renderer keeps the result and derives the rest from it, so culling follows.
// Scale the angle's tangent, so the game's own zooms keep their proportions.
REX_MIDASM_HOOK(FovScale, (PPCRegister& f1)) {
  const float scale = onechanbara::fov_scale;
  if (scale != 1) f1.f64 = f32(2 * std::atan(std::tan(f1.f64 / 2) * scale));
}
REX_MIDASM_AT(FovScale, 0x8261A1A8, before, f1);

// Camera turning: with the right stick held sideways sub_822927E0 orbits the camera a fixed 0.02
// rad per frame (f31), whatever the tilt; the game's own automatic swing uses up to 0.04, which is
// why the setting stops at 200%. Up and down move the height, tilt and distance between their
// limits in the other three (f12 is the frame step).
REX_MIDASM_HOOK(CameraSpeed, (PPCRegister& f)) { f.f64 = f32(f.f64 * onechanbara::camera_speed); }
REX_MIDASM_AT(CameraSpeed, 0x82292CF8, before, f31);
REX_MIDASM_AT(CameraSpeed, 0x8228FBB8, before, f12);
REX_MIDASM_AT(CameraSpeed, 0x8228FC4C, before, f12);
REX_MIDASM_AT(CameraSpeed, 0x8228FDE0, before, f12);
REX_MIDASM_AT(CameraSpeed, 0x8228FE74, before, f12);
REX_MIDASM_AT(CameraSpeed, 0x8229000C, before, f12);
REX_MIDASM_AT(CameraSpeed, 0x8229004C, before, f12);

// onechanbara.wide_camera_range: the gameplay camera (sub_822948B8, object r31) orbits at a fixed
// distance (+552, least +580) and only slides between two heights (+556 within +588..+592, +568
// within +604..+608), looking at a point 100 above the feet (+576). Let it go higher and lower;
// while it is low, also move it in and aim nearer the head, so it looks up at the character. The
// values are changed only for the length of the update: the game's own zoom, collision and reset
// code keeps working on its own distances.
namespace {
constexpr float kLowest = 35, kHighest = 500;  // the game's own are 50 and 200
constexpr float kHeightRange = 150;            // the game's own; the stick moves by 1% of it a frame
constexpr float kLowStart = 130;               // below this the camera moves in, fully at kLowest
constexpr float kLowDistance = 0.5f;           // of the normal distance, at the lowest point
constexpr float kLowAim = 35;                  // added to the aim height, at the lowest point
constexpr u32 kCameraLimits[] = {576, 580, 588, 592, 604, 608};
constexpr u32 kHeights[] = {556, 568};

struct {
  float scale = 1;  // of the distance; 0 while the setting is off
  float limits[std::size(kCameraLimits)];
} wide_camera;  // the game updates one gameplay camera at a time, on its main thread

float LoadF32(const void* base, u32 offset) {
  u8 b[4];
  std::memcpy(b, static_cast<const u8*>(base) + offset, 4);
  std::reverse(b, b + 4);
  float f;
  std::memcpy(&f, b, 4);
  return f;
}
void StoreF32(void* base, u32 offset, float f) {
  u8 b[4];
  std::memcpy(b, &f, 4);
  std::reverse(b, b + 4);
  std::memcpy(static_cast<u8*>(base) + offset, b, 4);
}

// How far into the low view a height is, 0 to 1.
float Lowness(float height) {
  return std::clamp((kLowStart - height) / (kLowStart - kLowest), 0.0f, 1.0f);
}

// How much the view tilts, in radians, per unit of height, with the game's own distance and aim.
float TiltPerUnit(float height, float distance, float aim, bool wide) {
  const auto tilt = [&](float h) {
    const float low = wide ? Lowness(h) : 0;
    return std::atan2(h - aim - kLowAim * low, distance * (1 - (1 - kLowDistance) * low));
  };
  return (tilt(height + 1) - tilt(height - 1)) / 2;
}

// The stick moves the height evenly, 1.5 a frame, which tilts the view up to four times slower than
// the 0.02 rad a frame it turns sideways. Returns what to multiply it by to tilt that fast too.
float TiltSpeed(const void* camera, float height) {
  const float distance = LoadF32(camera, 552) / wide_camera.scale;
  return std::clamp(0.02f / (1.5f * TiltPerUnit(height, distance, wide_camera.limits[0], true)),
                    1.0f, 20.0f);
}

// The two players' cameras. Which controller each player has is set by who presses Start: at the title
// for the first, when asked for the second.
int CameraOf(const void* camera, const u8* base) { return camera != base + 0x8625E230; }
u32 ControllerOf(int player, const u8* base) { return LoadGuest32(base, 0x8823B178 + 4 * player); }
float fade_share[2] = {1, 1};  // of the game's own distance each camera is at, for WideCameraFade

// onechanbara.mouse_camera: the game turns the camera at one speed however far the stick is held, so
// the mouse moves the camera itself: the heights the stick moves (+556 and +568) before the update,
// and the turn (f31) inside it.
// Only the camera of the player with the first controller, which is always the keyboard's.
constexpr float kMouseTurn = 0.0015f;  // radians per mouse count
const void* mouse_camera = nullptr;    // that camera, once it has been updated
float mouse_turn = 0;                  // still to be made: the game skips the turn in some updates
float mouse_reach = 0;                 // how far the mouse moves the camera in this update
int turn_age = 0;                      // updates since that turn came in; it lasts 3 at 60 FPS

// The CAMERA line of the game's options: with 0, holding the stick right or up looks right or up.
bool CameraReversed(const u8* base) { return LoadGuest32(base, 0x86279854) != 0; }

void MoveByMouse(void* camera, const u8* base) {
  using Clock = std::chrono::steady_clock;
  static Clock::time_point last;
  if (ControllerOf(CameraOf(camera, base), base) != 0) return;
  mouse_camera = camera;
  mouse_reach = 0;
  if (++turn_age * FrameShare() > 3) mouse_turn = 0;
  auto* input = REX_INTERFACE(rex::hid::IInputSystem);
  if (!input || input->GetPointerModeToApply() != rex::PointerMode::kLocked) return;
  const rex::PointerDelta moved = input->TakeMotion();
  const auto now = Clock::now();
  const bool stale = now - last > std::chrono::milliseconds(100);  // a pause or cutscene in between
  last = now;
  if (stale) mouse_turn = 0;
  if (stale || LoadF32(camera, 580) < 1) return;
  const float turn = kMouseTurn * onechanbara::mouse_sensitivity * (CameraReversed(base) ? -1 : 1);
  if (moved.dx != 0) turn_age = 0;
  mouse_turn += moved.dx * turn;
  if (moved.dy == 0) return;
  const bool wide = onechanbara::wide_camera_range;
  const float per_unit =
      TiltPerUnit(LoadF32(camera, 556), LoadF32(camera, 552), LoadF32(camera, 576), wide);
  const float rise = moved.dy * turn / std::max(per_unit, 0.0005f);
  for (const auto [height, least] : {std::pair{556u, 588u}, std::pair{568u, 604u}}) {
    const float low = wide ? kLowest : LoadF32(camera, least);
    const float high = wide ? kHighest : LoadF32(camera, least + 4);
    StoreF32(camera, height, std::clamp(LoadF32(camera, height) + rise, low, high));
  }
  mouse_reach = std::abs(rise);
}
}  // namespace

// onechanbara.camera_pull_in: the game keeps the camera at its full distance. It refuses a turn when
// one of the next 8 steps would put a wall in between, and swings the camera to another angle when one
// already is, so near walls and fences it can't be turned. Move it in to where nothing is in between
// instead, for the length of the update, and let it back out slowly.
namespace {
constexpr float kNearest = 90;      // the camera stays this far even with a wall closer than that
constexpr float kLooksOver = 160, kAbove = 240;  // heights where walls start to matter less, and stop to
constexpr float kWallMargin = 10;   // kept free behind the camera
constexpr float kClosest = 40;      // to the point looked at, with a wall the camera can't look over
constexpr float kPullIn = 0.2f;     // of the way left, a 60th of a second
constexpr float kLetOut = 0.015f;   // of the full distance, a 60th

struct Boom {
  float length = 0;
  float rise = 0;        // left over from where the camera was, eased out
  bool resumed = false;  // the game aimed the camera itself until now
  std::chrono::steady_clock::time_point last;
} booms[2];  // one for each player's camera
struct {
  bool on = false;
  float distance, height;  // the game's own, put back after the update
} pull;

// How far from the character (at +544) the camera can be in the direction x, z.
float FreeLength(PPCContext& c, u8* base, void* camera, float x, float z, float full) {
  const u8* target = base + LoadGuest32(static_cast<const u8*>(camera), 544) + 16;
  const float at[3] = {LoadF32(target, 0), LoadF32(target, 4), LoadF32(target, 8)};
  const float height = LoadF32(camera, 556);
  const u32 map = LoadGuest32(static_cast<const u8*>(camera), 548);
  const auto set = [](PPCVRegister& v, float vx, float vy, float vz) {
    v.f32[3] = vx, v.f32[2] = vy, v.f32[1] = vz, v.f32[0] = 1;
  };
  // The game's own test of a place for the camera: nothing in between, and on the map.
  const auto free = [&](float length) {
    const float px = at[0] + x * length, py = at[1] + height, pz = at[2] + z * length;
    c.r3.u64 = map;
    set(c.v1, px, py, pz);
    set(c.v2, at[0], at[1], at[2]);
    quit_menu::Call(c, base, sub_8227F7C0);
    if (c.r3.u32 != 2) return false;
    c.r3.u64 = map;
    c.r4.u64 = (c.r1.u32 - 0x100) & ~0xFu;  // in the room Call leaves; the floor below, not needed
    set(c.v1, px, py, pz);
    quit_menu::Call(c, base, sub_8227F6A0);
    return c.r3.u32 == 2;
  };
  // From high up the camera sees over the walls; moving in there would only be confusing.
  const float over = std::clamp((height - kLooksOver) / (kAbove - kLooksOver), 0.0f, 1.0f);
  const float nearest = std::lerp(std::min(kNearest, full), full, over);
  if (over == 1 || free(full)) return full;
  float least = 0, most = full;
  for (int i = 0; i < 7; ++i) {
    const float middle = (least + most) / 2;
    (free(middle) ? least : most) = middle;
  }
  return std::clamp(least - kWallMargin, nearest, full);
}

// The share of the way from one point to another that the stage's walls, floors and ceilings leave clear. The map
// above has no heights for walls; this is the game's test for sparks where a sword hits the stage. It reports
// any hit, not the nearest one, so ask again up to that hit.
float ClearShare(PPCContext& c, u8* base, u32 map, const float (&from)[3], const float (&to)[3]) {
  if (!LoadGuest32(base, map + 0x4432C)) return 1;  // the stage has no such mesh
  const u32 line = (c.r1.u32 - 0x100) & ~0xFu, normal = line + 32, hit = line + 48;  // in the room Call leaves
  float way[3], length = 0, share = 1;
  for (int i = 0; i < 3; ++i) {
    way[i] = to[i] - from[i];
    length += way[i] * way[i];
    StoreF32(base + line, 4 * i, from[i]);
  }
  StoreF32(base + line, 12, 1);
  StoreF32(base + line, 28, 1);
  if (length < 1) return 1;
  for (int tries = 0; tries < 12; ++tries) {
    for (int i = 0; i < 3; ++i) StoreF32(base + line, 16 + 4 * i, from[i] + way[i] * share);
    c.r3.u64 = map, c.r4.u64 = line, c.r5.u64 = normal, c.r6.u64 = hit;
    quit_menu::Call(c, base, sub_8227F4F0);
    if (c.r3.u32 == 0) break;
    float along = 0;
    for (int i = 0; i < 3; ++i) along += (LoadF32(base + hit, 4 * i) - from[i]) * way[i];
    share = std::clamp(along / length - 0.001f, 0.0f, share);
    if (share == 0) break;
  }
  return share;
}

void PullIn(PPCContext& c, u8* base, void* camera, float turn) {
  using Clock = std::chrono::steady_clock;
  const u8* target = base + LoadGuest32(static_cast<const u8*>(camera), 544) + 16;
  float x = LoadF32(camera, 16) - LoadF32(target, 0), z = LoadF32(camera, 24) - LoadF32(target, 8);
  const float now_at = std::hypot(x, z), full = LoadF32(camera, 552);
  if (!(now_at > 1) || !(full > 1)) return;
  x /= now_at, z /= now_at;
  const float s = std::sin(turn), co = std::cos(turn);
  const float to_x = z * s + x * co, to_z = z * co - x * s;
  float free = FreeLength(c, base, camera, to_x, to_z, full);
  // The camera sits on the line from the point it looks at to its full distance: end that before a real wall.
  const float height = LoadF32(camera, 556), aim = LoadF32(camera, 576);
  const float feet[3] = {LoadF32(target, 0), LoadF32(target, 4), LoadF32(target, 8)};
  const float arm = std::hypot(full, height - aim);
  const float clear = ClearShare(c, base, LoadGuest32(static_cast<const u8*>(camera), 548),
                                 {feet[0], feet[1] + aim, feet[2]},
                                 {feet[0] + to_x * full, feet[1] + height, feet[2] + to_z * full});
  const float wall = clear == 1 ? full : full * std::clamp(clear - kWallMargin / arm, std::min(kClosest / arm, 1.0f), 1.0f);
  free = std::min(free, wall);

  Boom& boom = booms[CameraOf(camera, base)];
  const auto now = Clock::now();
  boom.resumed = now - boom.last > std::chrono::milliseconds(100);
  boom.last = now;
  const float before = boom.resumed ? std::min(now_at, 2 * full) : boom.length;
  const float share = FrameShare(), nearer = (before - free) * (1 - std::pow(1 - kPullIn, share));
  boom.length = free < before ? std::max(free, before - std::max(nearer, share))
                              : std::min(free, before + full * kLetOut * share);
  boom.length = std::min(boom.length, wall);  // at once: from behind a wall there is nothing to see
  pull.on = true;
  pull.distance = full;
  pull.height = height;
  fade_share[CameraOf(camera, base)] *= std::min(boom.length / full, 1.0f);
  // As on an arm: the height above the point looked at shrinks along, so the view keeps its tilt.
  StoreF32(camera, 552, boom.length);
  StoreF32(camera, 556, aim + (pull.height - aim) * boom.length / full);
}
}  // namespace

// Both ways through sub_822927E0 have settled the turn here; +632 is the target while locked on, when
// the game aims the camera itself.
REX_MIDASM_HOOK(CameraTurn, (PPCContext& c, u8* r13_host, void* r31, PPCRegister& f31)) {
  const bool locked = LoadGuest32(static_cast<const u8*>(r31), 632) != 0;
  if (r31 == mouse_camera && mouse_turn != 0) {
    if (!locked) {
      f31.f64 = f32(f31.f64 + mouse_turn);
      mouse_reach += std::abs(mouse_turn) * LoadF32(r31, 552);
    }
    mouse_turn = 0;
  }
  if (onechanbara::camera_pull_in && !locked) {
    const PPCContext saved = c;
    PullIn(c, r13_host - c.r13.u32, r31, static_cast<float>(f31.f64));
    c = saved;
  }
}
REX_MIDASM_AT(CameraTurn, 0x82292D10, before, ctx, r13, r31, f31);

// The 8 steps ahead (r3: how many are free) don't matter then, and the first place tried is taken.
REX_MIDASM_HOOK(PullInAhead, (PPCRegister& r3)) {
  if (pull.on) r3.u64 = 8;
}
REX_MIDASM_AT(PullInAhead, 0x82292D84, before, r3);
REX_MIDASM_BRANCH(PullInPlace, (PPCContext& c, u8* r13_host, void* r31)) {
  if (!pull.on) return false;
  Boom& boom = booms[CameraOf(r31, r13_host - c.r13.u32)];
  float& y = c.v127.f32[2];  // of the place
  boom.rise = boom.resumed ? LoadF32(r31, 20) - y : boom.rise * std::pow(0.85f, FrameShare());
  y += boom.rise;
  return true;
}
REX_MIDASM_AT(PullInPlace, 0x82292E3C, before, 0x82293064, ctx, r13, r31);

// f1 is how far the camera may move in one update; past that the game stops turning it and glides it
// there. What the mouse moves comes on top. With camera_pull_in there is no gliding: it would aim for
// a place at the full height, and the camera eases by itself.
REX_MIDASM_HOOK(MouseReach, (void* r31, PPCRegister& f1)) {
  if (pull.on) f1.f64 = 1e6;
  if (r31 == mouse_camera && mouse_reach != 0) f1.f64 = f32(f1.f64 + mouse_reach);
}
REX_MIDASM_AT(MouseReach, 0x82294C70, before, r31, f1);

// After a move within that reach the game turns the camera once more by itself, always to the same side.
REX_MIDASM_BRANCH(PullInTurned, ()) { return pull.on; }
REX_MIDASM_AT(PullInTurned, 0x82294CA4, before, 0x82294CA8);

namespace {
// The game keeps the camera 10 under the ceiling, but only where there is floor below the camera: over
// furniture and walls it goes through, and lamps hang lower. With the wider range it gets that high, so
// lower the highest point to stay clear of the ceiling over the character and over the camera.
constexpr float kUnderCeiling = 40;
struct {
  float highest = kHighest;  // now, eased from room to room
  std::chrono::steady_clock::time_point last;
  float own[2], start[2];  // the heights (+556 and +568) before the update, and what it began with
} rooms[2];  // one for each player's camera

float HighestHere(PPCContext& c, u8* base, const void* camera) {
  const u32 map = LoadGuest32(static_cast<const u8*>(camera), 548);
  if (!map || !LoadGuest32(base, map + 0x44314)) return kHighest;  // the stage has no such map
  const PPCContext saved = c;
  const u8* target = base + LoadGuest32(static_cast<const u8*>(camera), 544) + 16;
  const float feet = LoadF32(target, 4);
  const u32 place = (c.r1.u32 - 0x100) & ~0xFu;  // in the room Call leaves
  float highest = kHighest;
  for (const u8* at : {target, static_cast<const u8*>(camera) + 16}) {
    c.r3.u64 = map, c.r4.u64 = place;
    c.v1.f32[3] = LoadF32(at, 0), c.v1.f32[2] = LoadF32(at, 4), c.v1.f32[1] = LoadF32(at, 8), c.v1.f32[0] = 1;
    quit_menu::Call(c, base, sub_8227F5B8);  // the ceiling there; 2 if the map has one
    const float room = LoadF32(base + place, 4) - feet;
    if (c.r3.u32 == 2 && room > 100) highest = std::min(highest, room - kUnderCeiling);  // else another floor's
  }
  c = saved;
  return std::max(highest, kLowest + kHeightRange);
}
}  // namespace

REX_MIDASM_HOOK(WideCameraBegin, (void* r31, PPCContext& c, u8* r13_host)) {
  u8* base = r13_host - c.r13.u32;
  if (in_play) play_ticks = 3;
  float& share = fade_share[CameraOf(r31, base)];
  pull.on = false;
  share = 1;
  wide_camera.scale = 0;
  const bool wide = onechanbara::wide_camera_range && LoadF32(r31, 580) >= 1;  // < 1: not set up yet
  auto& room = rooms[CameraOf(r31, base)];
  if (wide) {
    const float here = HighestHere(c, base, r31);
    const auto now = std::chrono::steady_clock::now();
    if (now - room.last > std::chrono::milliseconds(100)) room.highest = here;
    room.last = now;
    room.highest += (here - room.highest) * (1 - std::pow(here < room.highest ? 0.8f : 0.95f, FrameShare()));
    for (int i = 0; i < 2; ++i) {
      room.own[i] = LoadF32(r31, kHeights[i]);
      room.start[i] = std::min(room.own[i], room.highest);
      StoreF32(r31, kHeights[i], room.start[i]);
    }
  }
  MoveByMouse(r31, base);
  if (!wide) return;
  for (u32 offset : kHeights) StoreF32(r31, offset, std::min(LoadF32(r31, offset), room.highest));
  for (size_t i = 0; i < std::size(kCameraLimits); ++i)
    wide_camera.limits[i] = LoadF32(r31, kCameraLimits[i]);
  const float height = LoadF32(r31, 556);
  const float low = Lowness(height);
  share = wide_camera.scale = 1 - (1 - kLowDistance) * low;
  for (u32 offset : {552u, 564u, 580u}) StoreF32(r31, offset, LoadF32(r31, offset) * wide_camera.scale);
  StoreF32(r31, 576, LoadF32(r31, 576) + kLowAim * low);
  // Limits as far apart as the game's own, moving along with the camera: it moves by a share of that.
  const auto limit = [&](float at, u32 least) {
    const float from = std::clamp(at - kHeightRange / 2, kLowest, room.highest - kHeightRange);
    StoreF32(r31, least, from);
    StoreF32(r31, least + 4, from + kHeightRange);
  };
  limit(height, 588);
  limit(LoadF32(r31, 568), 604);
}
REX_MIDASM_AT(WideCameraBegin, 0x822948DC, before, r31, ctx, r13);

REX_MIDASM_HOOK(WideCameraEnd, (void* r31, PPCContext& c, u8* r13_host)) {
  if (pull.on) {
    StoreF32(r31, 552, pull.distance);
    StoreF32(r31, 556, pull.height);
  }
  if (wide_camera.scale == 0) return;
  for (u32 offset : {552u, 564u}) StoreF32(r31, offset, LoadF32(r31, offset) / wide_camera.scale);
  for (size_t i = 0; i < std::size(kCameraLimits); ++i)
    StoreF32(r31, kCameraLimits[i], wide_camera.limits[i]);
  // Back to the height chosen before a low ceiling, unless the player has moved the camera down since.
  const auto& room = rooms[CameraOf(r31, r13_host - c.r13.u32)];
  for (int i = 0; i < 2; ++i)
    if (room.own[i] > room.start[i] && LoadF32(r31, kHeights[i]) >= room.start[i] - 0.01f)
      StoreF32(r31, kHeights[i], room.own[i]);
}
REX_MIDASM_AT(WideCameraEnd, 0x82294FDC, before, r31, ctx, r13);

// f12 is the frame step the height moves by, in sub_8228FA40 (+568) and sub_8228FC68 (+556).
REX_MIDASM_HOOK(WideCameraTilt568, (void* r31, PPCRegister& f12)) {
  if (wide_camera.scale > 0) f12.f64 = f32(f12.f64 * TiltSpeed(r31, LoadF32(r31, 568)));
}
REX_MIDASM_AT(WideCameraTilt568, 0x8228FBBC, before, r31, f12);
REX_MIDASM_AT(WideCameraTilt568, 0x8228FC50, before, r31, f12);
REX_MIDASM_HOOK(WideCameraTilt556, (void* r31, PPCRegister& f12)) {
  if (wide_camera.scale > 0) f12.f64 = f32(f12.f64 * TiltSpeed(r31, LoadF32(r31, 556)));
}
REX_MIDASM_AT(WideCameraTilt556, 0x8228FDE4, before, r31, f12);
REX_MIDASM_AT(WideCameraTilt556, 0x8228FE78, before, r31, f12);

// The game fades out characters less than 130 deep in view (f1, in sub_822E2128), which the closer
// camera would always trip. Fade at the same share of the camera distance as before. The view (r30) has
// the number of its camera at +148; both are updated before either is drawn.
REX_MIDASM_HOOK(WideCameraFade, (void* r30, PPCRegister& f1)) {
  f1.f64 /= fade_share[LoadGuest32(static_cast<const u8*>(r30), 148) == 1];
}
REX_MIDASM_AT(WideCameraFade, 0x822E21A0, before, r30, f1);

// The game saves to the profile of the controller player 1 pressed Start on (r3), and says to sign in when
// it has none. There is one profile, the first controller's: use it whichever that was.
REX_MIDASM_HOOK(PlayerOneProfile, (PPCRegister& r3)) { r3.u64 = 0; }
REX_MIDASM_AT(PlayerOneProfile, 0x82623744, before, r3);  // sub_82623730, who is signed in
REX_MIDASM_AT(PlayerOneProfile, 0x82371E18, before, r3);  // sub_82371BF8, where to save

// The sky of chapter 11 and the start of 12 (Field\h06) is a ring of clouds, open at the top, showing the
// black the scene starts from when the camera looks up. Right before that area (r3) is drawn, fill
// the view with the grey the clouds fade into, with the game's own clear.
REX_MIDASM_HOOK(BridgeSkyColor, (PPCContext& c, u8* r13_host)) {
  constexpr u32 kDevice = 0x8823848C, kFieldArea = 0x44344, kBridge = 21;
  u8* base = r13_host - c.r13.u32;
  if (LoadGuest32(base, c.r3.u32 + kFieldArea) != kBridge) return;
  const PPCContext saved = c;
  c.r3.u64 = LoadGuest32(base, kDevice);
  c.r4.u64 = c.r5.u64 = 0;  // the whole view
  c.r6.u64 = 0xF;           // color only
  c.r7.u64 = 0xFF2C383D;
  c.f1.f64 = 0;
  c.r9.u64 = c.r10.u64 = 0;
  quit_menu::Call(c, base, sub_823FFD80);
  c = saved;
}
REX_MIDASM_AT(BridgeSkyColor, 0x82287278, before, ctx, r13);

// Every restart left a thread behind, with its events and buffers: when a level ends, sub_82224980
// tells one of the level's worker threads (sub_82224CE8) to stop, but doesn't wake it, so it
// never looked. Wake it and wait until it is gone, as the next level reuses its lock (r31), events and
// thread object. It can leave while it holds the lock: make that new, as the next level does anyway.
REX_MIDASM_HOOK(StopLevelWorker, (PPCContext& c, u8* r13_host)) {
  const u32 worker = c.r31.u32;
  u8* base = r13_host - c.r13.u32;
  quit_menu::Call(c, base, sub_8260E5A0);
  const u32 last_error = c.r3.u32;  // a file being loaded would take a new one for a dirty disc
  for (u32 event : {1076, 1148}) {
    c.r3.u64 = worker + event;
    quit_menu::Call(c, base, sub_82629978);  // set the event
  }
  // Its thread, which closes this handle itself when it ends: none or a bad one means it is gone.
  bool gone = true;
  if (const u32 thread = LoadGuest32(base, worker + 1084 + 4)) {
    c.r3.u64 = thread;
    c.r4.u64 = 5000;  // ms, it takes less than one; only so that a stuck worker can't freeze the game
    quit_menu::Call(c, base, sub_8260F228);  // wait
    gone = c.r3.u32 != 258;                  // timed out
  }
  if (gone) {
    c.r3.u64 = worker;
    quit_menu::Call(c, base, sub_82629AC8);  // a new lock
  }
  c.r3.u64 = last_error;
  quit_menu::Call(c, base, sub_82614330);
}
REX_MIDASM_AT(StopLevelWorker, 0x822249B0, before, ctx, r13);

// Each file the background loader (sub_82620D00) read stayed open: it forgets the handle without
// closing it. Its twin, sub_826209C8, closes it at this same point.
REX_MIDASM_HOOK(CloseLoadedFile, (PPCContext& c, u8* r13_host)) {
  u8* base = r13_host - c.r13.u32;
  c.r3.u64 = LoadGuest32(base, c.r30.u32 + 3680);
  quit_menu::Call(c, base, sub_8260DB20);
}
REX_MIDASM_AT(CloseLoadedFile, 0x82620DEC, before, ctx, r13);

// The game's arc-cosine (sub_821A4A20) gives NaN for anything above 1, which rounding can give for the
// angle between two directions; as a position it can crash the game.
REX_MIDASM_HOOK(ArcCosineRange, (PPCRegister& f1)) { f1.f64 = std::clamp(f1.f64, -1.0, 1.0); }
REX_MIDASM_AT(ArcCosineRange, 0x821A4A20, before, f1);

// The game draws a frame in three strips, one below the other. Its zoom blur (sub_823A8D90) and the glass of
// slashes and splashes (sub_8220BB58) copy the picture and draw from the copy, all while drawing a strip. The
// copy still had the previous frame in the strips to come, which left a line where two strips meet. So after
// such a copy finish all the strips, then go on with the picture put back, as sub_82627EF8 and sub_826280F8 do.
REX_MIDASM_HOOK(FinishStrips, (PPCContext& c, u8* r13_host)) {
  constexpr u32 kDevice = 0x8823848C, kInStrips = 0x8823E4A9;
  constexpr u32 kStates = 0x882384A8, kSampler = 0x88238610;  // what the game last set, one word each
  constexpr u32 kStateCount = 90, kSamplerCount = 20;
  u8* base = r13_host - c.r13.u32;
  if (!base[kInStrips]) return;
  const PPCContext saved = c;
  std::array<u32, kStateCount + kSamplerCount> before;
  for (u32 i = 0; i < before.size(); ++i) before[i] = LoadGuest32(base, kStates + 4 * i);
  static_assert(kStates + 4 * kStateCount == kSampler);

  c.r3.u64 = c.r4.u64 = 1;  // color and depth
  quit_menu::Call(c, base, sub_82627600);
  quit_menu::Call(c, base, sub_82627A58);  // end the strips
  quit_menu::Call(c, base, sub_82627C18);  // and begin again
  c.r3.u64 = LoadGuest32(base, kDevice);
  c.r4.u64 = c.r5.u64 = 0;  // the whole view
  c.r6.u64 = 0x3F;          // color, depth and stencil
  c.r7.u64 = 0xFF000000;
  c.f1.f64 = 1;  // as far as it goes
  c.r9.u64 = c.r10.u64 = 0;
  quit_menu::Call(c, base, sub_823FFD80);
  c.r3.u64 = c.r4.u64 = 1;
  quit_menu::Call(c, base, sub_82627998);  // put color and depth back

  for (u32 i = 0; i < before.size(); ++i) {
    if (LoadGuest32(base, kStates + 4 * i) == before[i] || before[i] == ~0u) continue;  // ~0: never set
    const bool state = i < kStateCount;
    c.r3.u64 = state ? i : 0;
    c.r4.u64 = state ? before[i] : i - kStateCount;
    c.r5.u64 = before[i];
    quit_menu::Call(c, base, state ? sub_82190170 : sub_8219C7F8);
  }
  c = saved;
}
REX_MIDASM_AT(FinishStrips, 0x823A8E08, before, ctx, r13);
REX_MIDASM_AT(FinishStrips, 0x823A8EF4, before, ctx, r13);

// The effects (sub_8220BB58) make two copies in every frame, but finishing the strips takes a while. So only do it
// after a copy that something was drawn from (sub_823F68C0 sets a texture) in the last 300 frames.
enum : u32 { kFirstCopy, kSecondCopy, kNoCopy };
u32 glass_copy = kNoCopy;
u32 glass_frames[kNoCopy] = {};  // how many more to finish the strips in
REX_MIDASM_HOOK(FinishGlassCopy, (PPCContext& c, u8* r13_host)) {
  glass_copy = u32(c.lr) == 0x8220BF64 ? kFirstCopy : kSecondCopy;
  if (!glass_frames[glass_copy]) return;
  --glass_frames[glass_copy];
  FinishStrips(c, r13_host);
}
REX_MIDASM_AT(FinishGlassCopy, 0x8220BF64, before, ctx, r13);
REX_MIDASM_AT(FinishGlassCopy, 0x8220C49C, before, ctx, r13);
REX_MIDASM_HOOK(UseGlassCopy, (PPCRegister& r5, PPCRegister& r13, u8* r13_host)) {
  constexpr u32 kTexture = 0x8823133C;
  if (glass_copy != kNoCopy && r5.u32 && r5.u32 == LoadGuest32(r13_host - r13.u32, kTexture))
    glass_frames[glass_copy] = 300;
}
REX_MIDASM_AT(UseGlassCopy, 0x823F68C0, before, r5, r13, r13);
REX_MIDASM_HOOK(EndGlassCopies, ()) { glass_copy = kNoCopy; }
REX_MIDASM_AT(EndGlassCopies, 0x8220C6F4, before);

// A character fading out near the camera is drawn in a pass of its own, also in three strips. After each strip
// sub_826280F8 saves the color and clears it (0x100), but not the depth: what the strip above left there cut
// holes in the character. Clear that too (0x200), to the 1 it already passes.
REX_MIDASM_HOOK(ClearStripDepth, (PPCRegister& r3, PPCRegister& r4, PPCRegister& r13, u8* r13_host)) {
  if (LoadGuest32(r13_host - r13.u32, r3.u32 + 12456)) r4.u64 |= 0x200;  // the device's depth surface
}
REX_MIDASM_AT(ClearStripDepth, 0x82628244, before, r3, r4, r13, r13);
