// Turns some monsters made once per frame, by the frame time: above 30 FPS Duramboros, Black Diablos and Lagombi turned
// further than they should (at 60 FPS Duramboros left his tail spin with a half turn instead of a quarter).
//
// These moves add to the monster's yaw (S+0x94, 65536 = a full turn; S = [em+0x1BE0]) in every update inside a window
// of their motion, by an amount made for 30 updates a second:
//   uEm046 (Duramboros, Rust Duramboros)
//     7/9, 7/13 (the end of the tail spin; knocked out of it)  0x0252FB08  16384 / (24 / (2 x motion speed))
//     7/10 (two quarter turns)                                 0x0252FDCC, 0x0252FE30  the same with 30 and 26
//     7/32 (a charge ending in a long turn on the spot)        0x02533D50  5461 / ((44 / (2 x speed)) x step / 2): it
//          divides by the frame time where the turn before it (0x02533CE0) multiplies, so it needs it twice
//   uEm006 (Black Diablos 7/22-7/25; the last two kinds are not used by any AI script)
//     0x023D0B3C +0xFF, 0x023D0B68 -0xFF, 0x023D0B94 +0x1FE, 0x023D0BC0 -0x1FE
//   uEm042 (Lagombi 2/39, 2/42)
//     0x02517D04 -0x5F8, 0x02517D14 +0x5F9
// Degrees in one move at 30 / 60 / 120 FPS: Duramboros 7/9 90 / 180 / 360, 7/32 390 / 480 / 839, Black Diablos 22 / 43 /
// 85, Lagombi 118 / 227 / 445 (the game's code run in an emulator; 7/32 also in recorded fights).
//
// Hooks (config/hooks.txt): each runs right after the instruction that made the amount and scales it by the frame time
// (em+0x1C in 1/60 s, x 0.5: 1.0 at 30 FPS). The game cuts the amount to a whole number next; it is rounded here
// instead, so small steps at high rates don't come up short. MH3U_EM_TURNS=0: the original (for comparing).
// Status: tested in game (US and JP, hidden hunters at 30 / 60 / 120 FPS, moves forced), degrees with the fix at any rate
// against without it at 60 / 120: Duramboros 7/9 and 7/13 about 90 (180 / 290), 7/10 180 (350 / 560), 7/32 360-420 with
// his aiming (530 / 820), Black Diablos 12 (28 / 49), Lagombi 108 (210 / 350). 7/26-7/29 not tried.
#include "monster_turns.h"
#include "game_addr.h"

#include <cmath>
#include <cstdlib>

#include "functions.h"

namespace mh3u::game {
namespace {

bool g_on = true;

// this update in 30 FPS frames; 1 (as the original) when it makes no sense
float frame_time(const uint8_t* base, uint32_t em) {
    const float t = ppc::ldf32(base, em + 0x1C) * 0.5f;
    return std::isfinite(t) && t > 0 && t <= 4.0f && g_on ? t : 1.0f;
}

// fN = the turn as a float: x the frame time, `times` times
template <int kReg, int kEm, int kTimes>
PPC_FUNC(scale_float) {
    const float t = frame_time(base, ctx.r[kEm]);
    if (t == 1.0f) return;
    const double v = std::nearbyint(ctx.f[kReg].ps0 * t * (kTimes == 2 ? t : 1.0f));
    ctx.f[kReg].ps0 = ctx.f[kReg].ps1 = ppc::round_single(v);
}

// rN = the yaw + kStep: the step x the frame time
template <int kReg, int kEm, int kStep>
PPC_FUNC(scale_step) {
    const float t = frame_time(base, ctx.r[kEm]);
    if (t == 1.0f) return;
    ctx.r[kReg] = static_cast<uint32_t>(ctx.r[kReg]) - static_cast<uint32_t>(kStep) +
                  static_cast<uint32_t>(static_cast<int32_t>(std::lround(kStep * t)));
}

}  // namespace

void register_monster_turns() {
    char* v = nullptr;
    size_t n = 0;
    if (_dupenv_s(&v, &n, "MH3U_EM_TURNS") == 0 && v) g_on = *v != '0';
    std::free(v);
    ppc::set_hook(V(0x0252FB08, 0x0252FEE8), &scale_float<13, 30, 1>);  // fdivs f13, f0, f13
    ppc::set_hook(V(0x0252FDCC, 0x025301AC), &scale_float<0, 31, 1>);   // fdivs f0, f12, f11
    ppc::set_hook(V(0x0252FE30, 0x02530210), &scale_float<12, 31, 1>);  // fdivs f12, f13, f12
    ppc::set_hook(V(0x02533D50, 0x02534130), &scale_float<10, 31, 2>);  // fdivs f10, f13, f9
    ppc::set_hook(V(0x023D0B3C, 0x023D1030), &scale_step<0, 29, 0xFF>);     // addi r0, r8, 0xFF
    ppc::set_hook(V(0x023D0B68, 0x023D105C), &scale_step<0, 29, -0xFF>);    // addi r0, r10, -0xFF
    ppc::set_hook(V(0x023D0B94, 0x023D1088), &scale_step<0, 29, 0x1FE>);    // addi r0, r8, 0x1FE
    ppc::set_hook(V(0x023D0BC0, 0x023D10B4), &scale_step<0, 29, -0x1FE>);   // addi r0, r10, -0x1FE
    ppc::set_hook(V(0x02517D04, 0x025180E4), &scale_step<5, 30, -0x5F8>);   // addi r5, r5, -0x5F8
    ppc::set_hook(V(0x02517D14, 0x025180F4), &scale_step<5, 30, 0x5F9>);    // addi r5, r8, 0x5F9
}

}  // namespace mh3u::game
