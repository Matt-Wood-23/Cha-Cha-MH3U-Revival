// The gunlance Wyvern's Fire push-back by the frame time, not per frame (above 30 FPS the blast pushed the hunter back
// much farther: 674 units at the console's 30 FPS, 975 at 60, 1570 at 120).
//
// Replaces: FUN_0205D6DC rotateY? (r3 = a vector, rotated in place about the vertical axis by the 16-bit angle in r4),
// changed only when it is called from 0x02877868 (returning to 0x0287786C). That call is in the gunlance's Wyvern's
// Fire action (group 4, action 0x11; its code starts at 0x02876D70 and is reached by tail branches from the gunlance
// action switch at 0x0287AF8C, so it has no entry of its own in functions.csv to override). In the blast phase (pad
// block +7 = 3), every frame inside a motion window (FUN_0285DE94 from frame 120.0), it rotates (0, 0, -5.0) by the
// hunter's facing (pad +0x120) and adds it to the position (pad +0xE0 / +0xE8) - without the frame time, so that part
// of the push went FPS / 30 times as far. The rest of the push-back (~370 units, the motion's own movement) already
// followed the frame time.
// Status: tested - read in the disassembly; seen with three hunters (30, 60 and 120 FPS) firing from the same spot:
// 670 / 970 / 1570 units of push-back; with this, 670 / 675 / 674 (the blast's 2.8 s unchanged).
// The original runs; at that one call site its result is scaled by the hunter's frame time (cUnit+0x1C in 1/60 s,
// x 0.5: 1.0 at 30 FPS), as windpress.cpp scales its push, so 30 FPS stays exactly the original. r31 there is the
// uPlayer (the code reads its pad block from r31 +0xE30 around the call).
//
// The same override (one per function) also scales the heavy bowgun's underwater recoil push (call at 0x02857ED4,
// returning to 0x02857ED8, r28 = the uPlayer): in the shot handler 0x02857728, underwater (r6 = 1) and for the heaviest
// recoil kind (r4 = 2 or 5: actions 0x2F, 0x32, 0x50 - ammo recoil minus gun recoil above 10, e.g. a Jhen Cannon with
// Crag S Lv2), every frame inside motion frames 8.0-110.0 it builds (0, 0, -10 x cos((f - 8) / 102 x 90 deg)),
// rotates it about X (0x0205D5F0) then Y (here) by the aim and adds it to the position. Seen with three hunters (30, 60,
// 120 FPS) firing from the same spot in Moga Woods area 7: 330 / 648 / 1110 units of push-back; with this, 340 / 332 /
// 328 and 329 / 327 / 328 (the shot's 2.3 s unchanged). tests_game test_bowgun_underwater_recoil.
#include "wyverns_fire.h"
#include "game_addr.h"

#include <bit>
#include <cmath>

#include "functions.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kPushCall = G(0x0287786C);  // return address of Wyvern's Fire's push rotate (bl at 0x02877868)
constexpr uint32_t kGunCall = G(0x02857ED8);   // return address of the bowgun recoil push rotate (bl at 0x02857ED4)

PPC_FUNC(rotate_y) {
    uint32_t player;
    if (ctx.lr == kPushCall) {
        player = ctx.r[31];
    } else if (ctx.lr == kGunCall) {
        player = ctx.r[28];
    } else {
        sub_0205D6DC__orig(ctx, base);
        return;
    }
    const uint32_t vec = ctx.r[3];
    sub_0205D6DC__orig(ctx, base);
    const float t = ppc::ldf32(base, player + 0x1C) * 0.5f;
    if (!std::isfinite(t) || t <= 0 || t > 50 || std::fabs(t - 1.0f) < 1e-4f) return;
    for (uint32_t a = vec; a < vec + 12; a += 4) ppc::st32(base, a, std::bit_cast<uint32_t>(ppc::ldf32(base, a) * t));
}

}  // namespace

void register_wyverns_fire() { ppc::set_override(G(0x0205D6DC), &rotate_y); }

}  // namespace mh3u::game
