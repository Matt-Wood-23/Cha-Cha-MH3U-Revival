// Multi-hit bowgun shots and Bow arrows run on the console's 30 Hz tick (above 30 FPS a Pierce shot's hits landed
// further apart along its path, so it left the monster with fewer of them; mh3u-revival issue #15).
//
// Replaces: 0x027D8A80 uShell006::move (vtable slot 9, 0x10075374; every bowgun shell), 0x027FAB90 uShell025::lateMove
// (slot 10, 0x10076F6C; Bow arrows) and 0x027FC42C uShell026::lateMove (slot 10, 0x100770B8; Arc Shot's rain). A
// shell's work block [+0x30] holds its subtype +2, state +4 (1 = in flight), hit count +6, age +0x14, position +0x30
// and velocity +0x70 (a 30 FPS frame's worth); its step +0x430 = mDeltaTime (+0x1C) * 0.5, 1.0 at 30 FPS.
// - Pierce S Lv1-3 / Dragon S (parameter table 0x1029764C, 0x30 a subtype: +0x2E = 8) and Pierce arrows (0x1029A064,
//   0x20 a subtype: +0x1E = 2): a hit turns the hitbox off and starts a 2.0 timer; the update it runs out in (the
//   second at 30 FPS) slows the shell to 0.7 and turns the hitbox back on before it moves. At 30 FPS that slow, armed
//   update covers the whole second frame; above, only its last part: the shell flies on at full speed unarmed until
//   then, and its armed sweep is shorter. One update more when rounding leaves the timer just over 0.
// - Normal S Lv3 (+0x2E = 6): the ricochet turns the hitbox back on in every update whose timer truncates to 0: two at
//   30 FPS, more above, the first of them at another point of its path.
// - Arc Shot's Focus / Wide rain (0x1029A5DC, 8 a subtype: +4 = 5 hits): a counter of 4 updates between two hits.
// Their in-flight update (which also hands the hitbox to sHitCheck, 0x0212DA30) runs once per 30 Hz tick with the
// console's frame time, on the frame nearest to the tick, and not at all in between; sHitCheck only looks at hitboxes
// handed in that frame and leaves its answer in the hitbox, so it waits for the next tick. At 30 FPS every frame is a
// tick, late ones too; a frame over 1.5 ticks (below 20 FPS) runs as it is. Every other shot hits once or times its hits
// by its step already.
// sHitCheck (FUN_02125154) counts a hitbox's start delay (+0x3C; the rain has one, each time it is turned on) and then
// its time on (+0x40) down by the frame time, in the frames it is handed in: a tick takes off the frames that were not.
// Status: tested in game, 30 to 144 FPS (US; JP at 30 and 120): Pierce S Lv3 5 hits a shot with the same gaps, Normal S
// Lv3 the same number of hits, Arc Shot's rain on the same frames as the original at 30.
#include "shell_tickrate.h"
#include "game_addr.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>

#include "functions.h"

namespace mh3u::game {
namespace {

// A console frame in 30 FPS frames: the Wii U shows 59.94 pictures a second and the game times itself by the clock in
// 1/60 s, so two pictures are 2.002. It decides timers that end on a whole frame: Pierce's 2.0 is over in the second
// frame (2.0 - 2.002 < 0), Normal S Lv3's 4.0 reads 0 from the third (4.0 - 3.003 = 0.997).
constexpr float kTick = 1.001f;

constexpr uint32_t kWork = 0x30, kDelta = 0x1C, kStep = 0x430;
// the work block's sHitCheck hitbox (+0xA8): on, the frames until it starts, the frames it stays on (1/60 s)
constexpr uint32_t kHitOn = 0xA8 + 5, kHitDelay = 0xA8 + 0x3C, kHitTime = 0xA8 + 0x40;
constexpr uint32_t kBowgunTable = G(0x1029764C), kArrowTable = G(0x1029A064), kRainTable = G(0x1029A5DC);

enum class Kind { Bowgun, Arrow, Rain };

// MH3U_SHELL_TICK=0: the original (for comparing); MH3U_SHELL_LOG=1: every update of a multi-hit shell printed, 2: of
// every bowgun shell, arrow and rain
bool env_is(const char* name, char want) {
    char* v = nullptr;
    size_t n = 0;
    const bool is = _dupenv_s(&v, &n, name) == 0 && v && *v == want;
    std::free(v);
    return is;
}
bool g_on = true, g_log = false, g_log_all = false;

std::mutex g_mutex;
std::map<uint32_t, float> g_clock;  // shells in flight: 30 FPS frames since the last tick (-0.5 .. 1)

bool hits_by_update(const uint8_t* base, Kind kind, uint32_t work) {
    const uint32_t sub = ppc::ld8(base, work + 2);
    switch (kind) {
        case Kind::Bowgun: {
            const uint32_t k = ppc::ld8(base, kBowgunTable + (sub < 0x30 ? sub * 0x30 : 0) + 0x2E);
            return k == 6 || k == 8;
        }
        case Kind::Arrow: return sub < 19 && ppc::ld8(base, kArrowTable + sub * 0x20 + 0x1E) == 2;
        case Kind::Rain: return sub < 16 && ppc::ld32(base, kRainTable + sub * 8 + 4) > 1;
    }
    return false;
}

void log_shell(const uint8_t* base, Kind kind, uint32_t self, uint32_t work, float t, bool ran) {
    std::printf("shell %08X kind %d sub %u state %u hits %u armed %u delay %.2f on %.2f age %.3f step %.4f ran %d pos %.2f %.2f %.2f vel %.2f "
                "%.2f %.2f\n",
                self, static_cast<int>(kind), ppc::ld8(base, work + 2), ppc::ld8(base, work + 4),
                ppc::ld8(base, work + 6), ppc::ld8(base, work + kHitOn), ppc::ldf32(base, work + kHitDelay), ppc::ldf32(base, work + kHitTime), ppc::ldf32(base, work + 0x14), t, ran ? 1 : 0,
                ppc::ldf32(base, work + 0x30), ppc::ldf32(base, work + 0x34), ppc::ldf32(base, work + 0x38),
                ppc::ldf32(base, work + 0x70), ppc::ldf32(base, work + 0x74), ppc::ldf32(base, work + 0x78));
}

void update(ppc::Context& ctx, uint8_t* base, Kind kind, ppc::GuestFunction orig) {
    const uint32_t self = ctx.r[3], work = ppc::ld32(base, self + kWork);
    if (!work || !hits_by_update(base, kind, work)) {
        orig(ctx, base);
        if (g_log_all && work) log_shell(base, kind, self, work, ppc::ldf32(base, self + kDelta) * 0.5f, true);
        return;
    }
    const float delta = ppc::ldf32(base, self + kDelta), t = delta * 0.5f;  // this frame, in 30 FPS frames
    bool tick = false;
    {
        const std::lock_guard lock(g_mutex);
        if (ppc::ld8(base, work + 4) != 1) {  // starting or ending: as it is, each frame
            g_clock.erase(self);
        } else if (g_on && std::isfinite(t) && t > 0 && t <= 1.5f) {
            float& clock = g_clock[self];
            clock += t;
            if (clock < kTick - 0.5f * t) {  // the next frame is nearer to the tick
                if (g_log) log_shell(base, kind, self, work, t, false);
                ctx.r[3] = 0;
                return;
            }
            // one tick a frame, however uneven the frames are: a slow one among fast ones must not run as it is (its
            // time isn't a console frame's, so the timers would end in between again); time over half a tick is dropped
            clock = std::clamp(clock - kTick, -0.5f, 0.5f);
            tick = true;
        }
    }
    if (tick) {
        const float step = ppc::ldf32(base, self + kStep);
        ppc::stf32(base, self + kDelta, 2.0f * kTick);
        ppc::stf32(base, self + kStep, kTick);  // uShell006 works it out again from the frame time; the others did before
        orig(ctx, base);
        ppc::stf32(base, self + kDelta, delta);
        ppc::stf32(base, self + kStep, step);
        if (ppc::ld8(base, work + kHitOn)) {  // just handed in: sHitCheck takes this frame's time off, the rest goes here
            constexpr float kLeast = 0.001f;  // ends with this frame's time
            const uint32_t timer = work + (ppc::ldf32(base, work + kHitDelay) > kLeast ? kHitDelay : kHitTime);
            const float left = ppc::ldf32(base, timer);
            if (left > kLeast) ppc::stf32(base, timer, std::max(left - (2.0f * kTick - delta), kLeast));
        }
    } else {
        orig(ctx, base);
    }
    if (g_log) log_shell(base, kind, self, work, t, true);
}

PPC_FUNC(bowgun_shell) { update(ctx, base, Kind::Bowgun, &sub_027D8A80__orig); }
PPC_FUNC(bow_arrow) { update(ctx, base, Kind::Arrow, &sub_027FAB90__orig); }
PPC_FUNC(arc_rain) { update(ctx, base, Kind::Rain, &sub_027FC42C__orig); }

}  // namespace

void register_shell_tickrate() {
    g_on = !env_is("MH3U_SHELL_TICK", '0');
    g_log_all = env_is("MH3U_SHELL_LOG", '2');
    g_log = g_log_all || env_is("MH3U_SHELL_LOG", '1');
    ppc::set_override(G(0x027D8A80), &bowgun_shell);
    ppc::set_override(G(0x027FAB90), &bow_arrow);
    ppc::set_override(G(0x027FC42C), &arc_rain);
}

}  // namespace mh3u::game
