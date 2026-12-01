// The sword and shield's underwater dive sinks the hunter by the frame time, not per frame (above 30 FPS the dive
// sank him much farther: 189 units at the console's 30 FPS, 384 at 60, 743 at 120).
//
// Replaces: FUN_0205DB18 rotateZXY? (r3 = a vector, rotated in place by the three 16-bit angles at r4: about Z
// (0x0205D7C8), X (0x0205D5F0), then Y (0x0205D6DC)), changed only when it is called from 0x028D4460 (returning to
// 0x028D4464). That call is in the SnS action handler 0x028D4238 (the SnS action switch at 0x028D44F4 sends actions
// 0x21 and 0x22 there; only 0x21, r4 = 1, pushes). 0x21 is the underwater follow-up after the lunge (X+A, action
// 0x18): X with the left stick down. In its first phase (pad block +7 = 1), every frame inside a motion window
// (FUN_0285DE94, frames 18.0-76.0) it builds (0, -10 x cos((f - 18) / 58 x 90 deg), 0), rotates it by the hunter's
// angles (pad +0x11C) and adds it to the position (pad +0xE0 / +0xE4 / +0xE8) - without the frame time, so the dive
// went FPS / 30 times as deep. Its forward movement (the motion's own) already followed the frame time.
// Status: tested - read in the disassembly; seen with three hunters (30, 60 and 120 FPS) diving from the same spot in
// Moga Woods area 7 (shown 11): 189 / 384 / 743 units of sink (3D distance 261 / 421 / 770); with this, 189 / 187 /
// 186 of sink, 3D distance 254-260 at all three (the dive's 2.1 s unchanged). tests_game test_sns_underwater_dive.
// The original runs; at that one call site its result is scaled by the hunter's frame time (cUnit+0x1C in 1/60 s,
// x 0.5: 1.0 at 30 FPS), as wyverns_fire.cpp does, so 30 FPS stays exactly the original. r30 there is the uPlayer
// (the code reads its pad block from r30 +0xE30 around the call).
#include "sns_dive.h"
#include "game_addr.h"

#include <bit>
#include <cmath>

#include "functions.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kDiveCall = G(0x028D4464);  // return address of the SnS dive's push rotate (bl at 0x028D4460)

PPC_FUNC(rotate_zxy) {
    if (ctx.lr != kDiveCall) {
        sub_0205DB18__orig(ctx, base);
        return;
    }
    const uint32_t vec = ctx.r[3], player = ctx.r[30];
    sub_0205DB18__orig(ctx, base);
    const float t = ppc::ldf32(base, player + 0x1C) * 0.5f;  // the frame time, 1.0 at 30 FPS
    if (!std::isfinite(t) || t <= 0 || t > 50 || std::fabs(t - 1.0f) < 1e-4f) return;
    for (uint32_t a = vec; a < vec + 12; a += 4) ppc::st32(base, a, std::bit_cast<uint32_t>(ppc::ldf32(base, a) * t));
}

}  // namespace

void register_sns_dive() { ppc::set_override(G(0x0205DB18), &rotate_zxy); }

}  // namespace mh3u::game
