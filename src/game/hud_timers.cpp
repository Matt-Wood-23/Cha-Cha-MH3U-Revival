// The low-air beep underwater (and the HUD gauges' other small timers) by time, not per frame: above 30 FPS the beep came
// FPS / 30 times too often.
//
// Replaces: FUN_02736F60 hudGaugeTimers? (uSysIDCockpit r3, the hunter's HUD record r4: +0 uPlayer, +4 its pad block;
// r5 = 0xFF), called once a frame by FUN_02738F2C (uSysIDCockpit slot 8). It counts in whole frames and never reads the
// frame time:
//   u16 +0x18C the air shown (+4 a frame up to the hunter's), u8 +0x18E the air gauge's fade (0xFF in water, -8 a frame
//   out of it), u8 +0x18F the low-air flash (1..0x32, 1..0x19 with no air left), u8 +0x190 the beep: +1 a frame while air
//   (pad +0x65C) is 25 or less; past 0x3C (0x1E with no air left) it plays sound 0xE6 and starts again at 0 (0x3C is
//   loaded while there is more air, so the first beep comes at once), u8 +0x192 a hit's 4-frame mark on the health
//   gauge, s16 +0x194 the health it last saw (a hit = a drop of more than a quarter of the gauge since).
// The beep came every 61 frames: 2.03 s at the console's 30 FPS, 1.02 s at 60, 0.51 s at 120. The air itself runs down by
// the frame time (one every 4.27 s at any rate).
// The original runs every frame (it does more than count), but these fields keep what it did to them only on the frame
// nearest to each 30 Hz tick; in between they are put back, and the beep can't come. The last health is put back with
// them, so a hit that lands in between is seen on the next tick. At 40 FPS and below every frame is a tick.
// Status: tested (US): the beep measured in the sound output every 2.03 s (1.03 s with no air left) at 30, 60, 120 and
// 144 FPS (US), and at 30, 60 and 120 (JP).
#include "hud_timers.h"
#include "game_addr.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "functions.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kMain = G(0x103CEA44), kDeltaTime = 0x7C;  // sMain, its mDeltaTime (1/60 s units)
// the record's timers, +0x18C..+0x195; +0x191 among them is no timer (a state written every frame): left as written
constexpr uint32_t kTimers = 0x18C, kBeep = 0x190, kState = 0x191;
constexpr size_t kTimersSize = 10;

uint32_t g_record = 0;  // game thread only; there is one record, the local hunter's
float g_clock = 0;      // 30 FPS frames since the last tick (-0.5 .. 1)

// this frame is the nearest one to a 30 Hz tick
bool on_tick(const uint8_t* base, uint32_t record) {
    const uint32_t main = ppc::ld32(base, kMain);
    const float t = main ? ppc::ldf32(base, main + kDeltaTime) * 0.5f : 1.0f;  // this frame, in 30 FPS frames
    if (record != g_record || !std::isfinite(t) || t <= 0 || t >= 0.75f) {
        g_record = record;
        g_clock = 0;
        return true;
    }
    g_clock += t;
    if (g_clock < 1.0f - 0.5f * t) return false;  // the next frame is nearer
    g_clock = std::clamp(g_clock - 1.0f, -0.5f, 0.5f);
    return true;
}

PPC_FUNC(gauge_timers) {
    const uint32_t record = ctx.r[4];
    if (!record || on_tick(base, record)) {
        sub_02736F60__orig(ctx, base);
        return;
    }
    std::array<uint8_t, kTimersSize> keep{};
    std::memcpy(keep.data(), base + record + kTimers, kTimersSize);
    ppc::st8(base, record + kBeep, 0);  // far from its limit: no beep in this call
    sub_02736F60__orig(ctx, base);
    keep[kState - kTimers] = ppc::ld8(base, record + kState);
    std::memcpy(base + record + kTimers, keep.data(), kTimersSize);
}

}  // namespace

void register_hud_timers() { ppc::set_override(G(0x02736F60), &gauge_timers); }

}  // namespace mh3u::game
