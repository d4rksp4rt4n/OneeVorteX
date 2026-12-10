// onechanbara - ReXGlue Recompiled Project

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iterator>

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

// Proportional text. The font (font.bin) is a full-width Japanese font: Latin letters sit centered
// in 32-texel cells and every character advances a whole cell, so "title" reads "t i t l e". Draw
// each glyph from its ink's left edge and advance by its ink width plus kTextGap instead.
// Digits keep one width so counters don't jitter. Characters outside the table (kana, kanji,
// symbols) keep the cell. Ink columns measured from font.bin's alpha at > 48/255.
namespace {
struct Ink {
  u8 left, right;  // ink columns [left, right) of the 32-texel cell; right == 0: keep the cell
};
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
REX_MIDASM_HOOK(TextInkStart, (PPCContext& c, void* r30)) {
  if (const Ink* ink = InkOf(CharAt(r30))) AddF32(c.f31, -c.f22.f64 * ink->left);
}
REX_MIDASM_AT(TextInkStart, 0x823F0F18, before, ctx, r30);

// After the fixed advance (32 * f22 + f28): undo the bearing shift and swap in the ink width.
REX_MIDASM_HOOK(TextInkAdvance, (PPCContext& c, void* r30)) {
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
  const u32 ch = CharAt(r3);
  AddF32(c.f8, c.f10.f64 * AdvanceDelta(ch) + UndoTightening(ch, c.f3.f64));
}
REX_MIDASM_AT(TextInkMeasure, 0x823F0DD4, before, ctx, r3);

// Story dialog typewriter (sub_82221D80) draws one character at a time through sub_823F0E10 and
// advances its own pen f30 by a fixed f23 (a cell) or f26 (a space) per character (r11); both of
// its loops join here after the advance.
REX_MIDASM_HOOK(DialogInkAdvance, (PPCContext& c, u32 r11)) {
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
u32 LoadGuest32(const u8* base, u32 addr) {
  const u8* p = base + addr;
  return u32(p[0]) << 24 | u32(p[1]) << 16 | u32(p[2]) << 8 | p[3];
}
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
