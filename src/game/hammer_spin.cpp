// The hammer spin counted by loops, not by the frame time (above 30 FPS the golf swing out of the spin could not be
// done: every press ended the spin in the backward swing).
//
// Replaces: FUN_0287F638 hammerSpin? (r3 = the uPlayer), the land spin after a level-3 charge is released while moving
// (hammer action 0x18; pad block +8 counts the loops down from 4), and FUN_028812D8 hammerSpinWater?, its underwater
// copy (hammer action 0x36 -> golf swing 0x38 / backward swing 0x39, move lists 0x102AD934 / 0x102AD8F4). At each loop
// end (motion frame 44, window check FUN_0285DE94) both keep pad +0x90 in +0x94 and add *(pad +0x98) to +0x90: the
// hunter's frame time x 0.5 (uPlayer +0x27A8: 1.0 at the console's 30 FPS, 0.5 at 60). While loops remain and
// +0x90 >= 2.0 (0x1007DEBC) they swap the spin's move list (land 0x102AD874 -> 0x102AD8B4; underwater 0x102AD8F4 ->
// 0x102AD934) through FUN_028B2C4C; the press is taken at the last loop end (motion frames 44-45). At 30 FPS +0x90
// reads 1, 2, 3 at the loop ends and the golf list is in from the second; at 60 it reads 0.5, 1.0, 1.5 and the golf
// list never goes in.
// Status: tested - read in the disassembly; seen with hunters on the same input (charge to level 3, walk/swim,
// release, the attack button 0.1 s before the last loop ends): golf swing at 30 FPS, backward swing at 60/120; with
// this, the golf swing at all rates and +0x90 1, 2, 3 at all rates (both land and underwater).
// The originals run with +0x98 pointed at a constant 1.0 (0x10029C08) for the call, as grab_escape.cpp does, so each
// loop counts 1 at every frame rate; nothing else in either call reads that pointer (FUN_0287F638 / FUN_028812D8 and
// their identical 74-function call trees, four levels down).
#include "hammer_spin.h"
#include "game_addr.h"

#include "functions.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kOne = G(0x10029C08);  // .rodata float 1.0

void run_spin(ppc::Context& ctx, uint8_t* base, ppc::GuestFunction orig) {
    const uint32_t pad = ppc::ld32(base, ctx.r[3] + 0xE30);
    if (!pad) {
        orig(ctx, base);
        return;
    }
    const uint32_t frame_time = ppc::ld32(base, pad + 0x98);
    ppc::st32(base, pad + 0x98, kOne);
    orig(ctx, base);
    ppc::st32(base, pad + 0x98, frame_time);
}

PPC_FUNC(hammer_spin) { run_spin(ctx, base, &sub_0287F638__orig); }
PPC_FUNC(hammer_spin_water) { run_spin(ctx, base, &sub_028812D8__orig); }

}  // namespace

void register_hammer_spin() {
    ppc::set_override(G(0x0287F638), &hammer_spin);
    ppc::set_override(G(0x028812D8), &hammer_spin_water);
}

}  // namespace mh3u::game
