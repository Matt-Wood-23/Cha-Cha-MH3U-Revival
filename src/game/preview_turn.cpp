// Turning your hunter in the item box's and the Smithy's previews by the frame time, not per frame (above 30 FPS the
// hunter spun FPS / 30 times too fast: 169 degrees a second at 30, 929 at 165, measured 2026-12-20).
//
// Replaces: FUN_021F0C34 previewTurn? (menu r3, uPlayer r4), called once a frame by FUN_021F0CB8 while a box screen
// shows the hunter (the box menu, Equip, Change Appearance: they all share it), and its twin FUN_021CDB24
// smithyPreviewTurn? (the same arguments; called from FUN_021CDBA8 and FUN_022073xx, the Smithy's equipment display).
// While the left stick is held left or right (pad bits 0x08000000 / 0x04000000) each takes 0x400 from or adds 0x400
// to the hunter's angle (pad block [uPlayer +0xE30] +0x180, u32; the Smithy's: +0xB4, u16; 0x10000 = a full turn),
// never using the frame time.
// The original runs; the step it made becomes step x frame time / 2 (sMain mDeltaTime [0x103CEA44]+0x7C, 2.0 at 30
// FPS), so 30 FPS stays exactly the original.
#include "preview_turn.h"
#include "game_addr.h"

#include <cmath>

#include "functions.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kMain = G(0x103CEA44), kDeltaTime = 0x7C;  // sMain, its mDeltaTime (1/60 s units)
constexpr uint32_t kPad = 0xE30, kBoxAngle = 0x180, kSmithyAngle = 0xB4;

// the step the original made (after - before, as a signed angle) -> step x frame time / 2, or 0 to leave it as it is
int32_t scaled(uint8_t* base, int32_t step) {
    const uint32_t main = ppc::ld32(base, kMain);
    if (!step || !main) return 0;
    const float t = ppc::ldf32(base, main + kDeltaTime) * 0.5f;  // 1.0 at 30 FPS
    if (!std::isfinite(t) || t <= 0 || t > 4 || std::fabs(t - 1.0f) < 1e-4f) return 0;
    return static_cast<int32_t>(std::lround(static_cast<float>(step) * t));
}

PPC_FUNC(preview_turn) {
    const uint32_t pad = ppc::ld32(base, ctx.r[4] + kPad);
    const uint32_t before = pad ? ppc::ld32(base, pad + kBoxAngle) : 0;
    sub_021F0C34__orig(ctx, base);
    if (!pad) return;
    if (const int32_t s = scaled(base, static_cast<int32_t>(ppc::ld32(base, pad + kBoxAngle) - before)))
        ppc::st32(base, pad + kBoxAngle, before + static_cast<uint32_t>(s));
}

PPC_FUNC(smithy_preview_turn) {
    const uint32_t pad = ppc::ld32(base, ctx.r[4] + kPad);
    const uint16_t before = pad ? ppc::ld16(base, pad + kSmithyAngle) : 0;
    sub_021CDB24__orig(ctx, base);
    if (!pad) return;
    if (const int32_t s = scaled(base, static_cast<int16_t>(ppc::ld16(base, pad + kSmithyAngle) - before)))
        ppc::st16(base, pad + kSmithyAngle, static_cast<uint16_t>(before + s));
}

}  // namespace

void register_preview_turn() {
    ppc::set_override(G(0x021F0C34), &preview_turn);
    ppc::set_override(G(0x021CDB24), &smithy_preview_turn);
}

}  // namespace mh3u::game
