// The buff icons beside a hunter's name cycled by the frame time, not per frame (above 30 FPS each icon showed for
// 30 / FPS of its 0.70 s).
//
// Replaces: FUN_027385E4 hudCondIconStep? (r5:r6 = the active-icon mask, high word first; r7 = the icon count; r8 =
// u8 state[2]: the icon shown, its countdown), a leaf called once a frame per name plate by FUN_02738764 (Tri's
// hud_cond_icon_cycle_step). With no icon on, the countdown is -1. Otherwise it counts down once a frame while the
// icon shown is still on and is loaded with 20 (`li r12, 0x14`: 0x0273865C on the first pick, 0x0273873C on moving
// to the next icon that is on), so each icon showed for 21 frames: 0.70 s at the console's 30 FPS, 0.35 s at 60.
// Status: wip - read in the disassembly; the Cemu pack's equivalent (MH3U_FPS_Cap, the load 41 at 60 FPS) measured
// 0.697 s per icon on screen.
// The original runs; when it loaded the countdown, the load becomes the frame count that lasts 21 frames of 30 FPS at
// the game's frame time (sMain mDeltaTime [0x103CEA44]+0x7C, 2.0 at 30 FPS), so 30 FPS stays exactly the original.
#include "buff_icons.h"
#include "game_addr.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "functions.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kMain = G(0x103CEA44), kDeltaTime = 0x7C;  // sMain, its mDeltaTime (1/60 s units)
constexpr int kLoad = 20;

// MH3U_BUFF_ICONS_LOG=1: each name plate's icon state address, once (tests_game/test_fps.py polls it)
void note_state(uint32_t state) {
    static const bool on = [] {
        char* v = nullptr;
        size_t n = 0;
        const bool set = _dupenv_s(&v, &n, "MH3U_BUFF_ICONS_LOG") == 0 && v && *v && *v != '0';
        std::free(v);
        return set;
    }();
    static std::set<uint32_t> seen;
    if (on && seen.insert(state).second) std::printf("buff icons: state 0x%08X\n", state);
}

PPC_FUNC(icon_step) {
    const uint32_t state = ctx.r[8], shown = ppc::ld8(base, state);
    const uint64_t mask = uint64_t{ctx.r[5]} << 32 | ctx.r[6];
    const int before = static_cast<int8_t>(ppc::ld8(base, state + 1));
    const bool counting = before > 0 && shown < 64 && (mask >> shown & 1);  // this call counts down, no load
    if (mask) note_state(state);
    sub_027385E4__orig(ctx, base);
    if (counting || static_cast<int8_t>(ppc::ld8(base, state + 1)) != kLoad) return;
    const uint32_t main = ppc::ld32(base, kMain);
    if (!main) return;
    const float t = ppc::ldf32(base, main + kDeltaTime) * 0.5f;  // 1.0 at 30 FPS
    if (!std::isfinite(t) || t <= 0 || t > 50 || std::fabs(t - 1.0f) < 1e-4f) return;
    const long frames = std::lround((kLoad + 1) / t) - 1;
    ppc::st8(base, state + 1, static_cast<uint8_t>(std::clamp<long>(frames, 1, 127)));  // a signed byte
}

}  // namespace

void register_buff_icons() { ppc::set_override(G(0x027385E4), &icon_step); }

}  // namespace mh3u::game
