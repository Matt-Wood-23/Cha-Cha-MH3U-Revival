// Alatreon's running turn by the frame time, not per frame (above 30 FPS it turned FPS / 30 times as far: at 60 a
// slight turn became about a semicircle).
//
// Alatreon's run (0x0249A78C, entered only by tail branches from uEm024::vf50's action dispatch, so the recomp keeps
// it inside vf50) adds a fixed step to its yaw (S+0x94, 16 bits; S = [em+0x1BE0]) each update, by the turn kind r28
// (2..5: +0x100, -0x100, +0x180, -0x180): in state 1 inside the motion window (0x0249AB54-0x0249ABBC), in state 2
// always (0x0249AF6C-0x0249AFD4). None of it uses the frame time. Status: wip - read in the disassembly; the Cemu
// pack's equivalent (MH3U_FPS_Cap, half the steps at 60 FPS) measured the run turn going from 85 to 43 degrees a
// second at 60, the console's rate.
//
// Replaces (r3 = the uEm024 at all four calls; other callers get the original as is):
//   FUN_025B9038 motionWindow? - called just before the state 1 steps (return address 0x0249AB08): the yaw is noted;
//                                and just after them (0x0249ABD8): the step is scaled
//   FUN_025D24B8               - called just before the state 2 steps (0x0249AF38): the yaw is noted
//   FUN_0249A6D8               - called just after them (0x0249AFE0): the step is scaled
// When the yaw moved by exactly one of the four steps since it was noted, the step is scaled by the monster's frame
// time (cUnit+0x1C in 1/60 s, x 0.5: 1.0 at 30 FPS), so 30 FPS stays exactly the original.
#include "alatreon_turn.h"
#include "game_addr.h"

#include <cmath>

#include "functions.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kStatus = 0x1BE0, kYaw = 0x94;
constexpr uint32_t kBefore1 = G(0x0249AB08), kAfter1 = G(0x0249ABD8), kBefore2 = G(0x0249AF38), kAfter2 = G(0x0249AFE0);

struct Noted {
    uint32_t s = 0, yaw = 0;
} g_noted;

void note(const uint8_t* base, uint32_t em) {
    const uint32_t s = ppc::ld32(base, em + kStatus);
    g_noted = {s, s ? ppc::ld32(base, s + kYaw) : 0};
}

void scale_step(uint8_t* base, uint32_t em) {
    const Noted n = g_noted;
    g_noted = {};
    const uint32_t s = ppc::ld32(base, em + kStatus);
    if (!s || n.s != s) return;
    const int step = static_cast<int16_t>((ppc::ld32(base, s + kYaw) - n.yaw) & 0xFFFF);
    if (step != 0x100 && step != -0x100 && step != 0x180 && step != -0x180) return;
    const float t = ppc::ldf32(base, em + 0x1C) * 0.5f;
    if (!std::isfinite(t) || t <= 0 || t > 50 || std::fabs(t - 1.0f) < 1e-4f) return;
    ppc::st32(base, s + kYaw, (n.yaw + static_cast<uint32_t>(std::lround(step * t))) & 0xFFFF);
}

PPC_FUNC(motion_window) {
    const uint32_t em = ctx.r[3], lr = ctx.lr;
    if (lr == kAfter1) scale_step(base, em);
    sub_025B9038__orig(ctx, base);
    if (lr == kBefore1) note(base, em);
}

PPC_FUNC(before_state2) {
    const uint32_t em = ctx.r[3], lr = ctx.lr;
    sub_025D24B8__orig(ctx, base);
    if (lr == kBefore2) note(base, em);
}

PPC_FUNC(after_state2) {
    if (ctx.lr == kAfter2) scale_step(base, ctx.r[3]);
    sub_0249A6D8__orig(ctx, base);
}

}  // namespace

void register_alatreon_turn() {
    ppc::set_override(G(0x025B9038), &motion_window);
    ppc::set_override(G(0x025D24B8), &before_state2);
    ppc::set_override(G(0x0249A6D8), &after_state2);
}

}  // namespace mh3u::game
