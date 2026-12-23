// How fast monsters notice hunters and lose interest again, at any frame rate: from 120 FPS on, a meter that should run
// down slowly stood still, and at 60 FPS slow ones ran a fifth slower than at 30.
//
// Replaces (r3 = the monster; called once per update by FUN_025AD9CC, nothing returned):
//   FUN_025A9CC4  the noticing meters, 0..20000: S+0x3DC per hunter, S+0x3EC per Cha-Cha companion (S = [em+0x1BE0])
//   FUN_025AA9D4  the attention scores, 0..20000: S+0x340 per hunter, then companions and other monsters (+0x358)
// Both do `value += (int)(rate * step * 0.5)` with small rates (the meters' defaults: +300 / 15 / 10 / 5 by distance, -5
// and -2 when the hunter is far off or can't be seen), so the cut to a whole number loses them: -2 adds nothing from
// 120 FPS up, and any rate of 1 nothing from 31. MHGU has the same two functions; there it kept monsters that had fled to
// their nest from going to sleep (MHGU Recomp's hatestep.c).
//
// Here each runs on the frame nearest to a 30 Hz tick with a whole 30 FPS frame's step (2.0), and not in between. All
// they do is move these values. At 40 FPS and below every frame is a tick; a frame over 1.5 ticks (below 20 FPS) runs as
// it is. MH3U_EM_NOTICE=0: the original (for comparing).
// Status: tested in game (US and JP): the meter of a Duramboros far from the hunter runs down 150 a second at 30, 60 and
// 120 FPS (without: 132 / 126 / 99). The scores use the same code; not measured on their own. Whether 3U's monsters
// failed to go to sleep because of it was not looked at.
#include "monster_notice.h"
#include "game_addr.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

#include "functions.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kStep = 0x1C;  // the monster's frame time in 1/60 s

bool g_on = true;

struct Clock {
    uint32_t em = 0;
    float t = 0;        // 30 FPS frames since the last tick (-0.5 .. 1)
    uint32_t used = 0;  // when it last ran, for giving its place to another monster
};
using Clocks = std::array<Clock, 48>;  // the game has room for 32 monsters
Clocks g_meters, g_scores;             // game thread only
uint32_t g_now = 0;

// this frame is the monster's nearest one to a 30 Hz tick
bool on_tick(Clocks& clocks, uint32_t em, float t) {
    auto c = std::find_if(clocks.begin(), clocks.end(), [em](const Clock& x) { return x.em == em; });
    if (c == clocks.end()) {
        c = std::min_element(clocks.begin(), clocks.end(), [](const Clock& a, const Clock& b) { return a.used < b.used; });
        *c = {em, 1.0f, 0};  // new: its first frame is a tick
    }
    c->used = ++g_now;
    c->t += t;
    if (c->t < 1.0f - 0.5f * t) return false;  // the next frame is nearer
    c->t = std::clamp(c->t - 1.0f, -0.5f, 0.5f);
    return true;
}

void run(ppc::Context& ctx, uint8_t* base, Clocks& clocks, ppc::GuestFunction orig) {
    const uint32_t em = ctx.r[3];
    const float step = ppc::ldf32(base, em + kStep), t = step * 0.5f;
    if (!g_on || !std::isfinite(t) || t <= 0 || t > 1.5f) {
        orig(ctx, base);
        return;
    }
    if (t < 0.75f && !on_tick(clocks, em, t)) return;
    ppc::stf32(base, em + kStep, 2.0f);
    orig(ctx, base);
    ppc::stf32(base, em + kStep, step);
}

PPC_FUNC(notice_meters) { run(ctx, base, g_meters, &sub_025A9CC4__orig); }
PPC_FUNC(attention_scores) { run(ctx, base, g_scores, &sub_025AA9D4__orig); }

}  // namespace

void register_monster_notice() {
    char* v = nullptr;
    size_t n = 0;
    if (_dupenv_s(&v, &n, "MH3U_EM_NOTICE") == 0 && v) g_on = *v != '0';
    std::free(v);
    ppc::set_override(G(0x025A9CC4), &notice_meters);
    ppc::set_override(G(0x025AA9D4), &attention_scores);
}

}  // namespace mh3u::game
