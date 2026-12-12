// Bowgun / bow / turret aim pitch accumulated in float instead of truncating to s8 every frame (at 60+ FPS vertical
// aim slowed down, at 120 FPS the ramp froze at 0 and full-stick speed halved, and at 144+ FPS `4 * delta * 0.5 < 1.0`
// truncated every step away from 0 to 0 so vertical aiming stopped completely; mh3u-revival issue #15).
//
// Replaces:
//   FUN_028D2320 aimPitch?       (r3 = uPlayer, r4 = int step +-1/+-2/+-4/+-5): updates s8 pad+0xE87 (range -100..+100;
//                                bowgun scope / quick-aim / crouching fire land & underwater, bow land & underwater,
//                                gunlance) via `(int8_t)((float)cur + (float)step * (uPlayer+0x1C * 0.5f))` with
//                                fctiwz (truncate toward 0).
//   FUN_028A4A64 turretAimPitch? (r3 = uPlayer, r4 = int step): identical s8 truncation on pad+0xB2D (range -100..+100;
//                                mounted ballista / turret, mode 2 of FUN_028A4BA8), then converts pad+0xB2D to s16
//                                angle pad+0xE02.
// Yaw in FUN_028A4BA8 uses 16-bit angle units (~400 per 30 Hz frame) so truncation loss is negligible; pitch uses a
// tiny s8 (-100..+100, step 1..5 per 30 Hz frame) so every sub-integer step is dropped toward 0 on every update.
// Fix: keep a continuous float pitch per channel, resynced whenever the player pointer changes or external code writes
// the s8 field (e.g. scope reset), clamp to [-100, +100], and write `(int8_t)trunc(pos)`. At 30 FPS (t == 1.0) `pos`
// stays an exact integer on every frame - identical to stock. For FUN_028A4A64, the original runs with r4 = 0 after
// updating pad+0xB2D so its exact pad+0xB2D -> pad+0xE02 conversion stays untouched.
#include "bowgun_aim.h"
#include "game_addr.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "functions.h"

namespace mh3u::game {
namespace {

struct PitchAcc {
    uint32_t player = 0;
    int8_t last = 0;
    float pos = 0.0f;
    bool valid = false;

    void step(uint8_t* base, uint32_t self, uint32_t offset, int32_t raw_step) {
        const uint32_t pad = ppc::ld32(base, self + 0xE30);
        if (!pad) return;
        const int8_t cur = static_cast<int8_t>(base[pad + offset]);
        float t = ppc::ldf32(base, self + 0x1C) * 0.5f;  // 1.0 at 30 FPS
        if (!std::isfinite(t) || t <= 0.0f || t > 50.0f) t = 1.0f;
        if (!valid || self != player || cur != last) {
            player = self;
            pos = static_cast<float>(cur);
            valid = true;
        }
        pos = std::clamp(pos + static_cast<float>(raw_step) * t, -100.0f, 100.0f);
        const auto out = static_cast<int8_t>(static_cast<int>(std::trunc(pos)));
        base[pad + offset] = static_cast<uint8_t>(out);
        last = out;
    }
};

PitchAcc g_bowgun_pitch;
PitchAcc g_turret_pitch;

PPC_FUNC(aim_pitch) {
    g_bowgun_pitch.step(base, ctx.r[3], 0xE87, static_cast<int32_t>(ctx.r[4]));
}

PPC_FUNC(turret_aim_pitch) {
    g_turret_pitch.step(base, ctx.r[3], 0xB2D, static_cast<int32_t>(ctx.r[4]));
    ctx.r[4] = 0;
    sub_028A4A64__orig(ctx, base);
}

}  // namespace

void register_bowgun_aim() {
    ppc::set_override(G(0x028D2320), &aim_pitch);
    ppc::set_override(G(0x028A4A64), &turret_aim_pitch);
}

}  // namespace mh3u::game
