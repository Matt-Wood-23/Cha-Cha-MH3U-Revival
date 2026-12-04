// The Jhen Mohran arena's sailing boats made independent of the frame rate (above 30 FPS the boats beside the ship
// rushed back and forth FPS / 30 times too fast).
//
// Replaces: 0x02359AA4 uEffect053::move (vtable slot 9; uEffect053 = the sand ship's set - sailing boats, ballista
// boats, gong, dragonator -, DTI vtable 0x100336B0, a cUnit) and 0x02358624 (its step machine for a sailing boat, r4 =
// the boat's index; the only caller ignores the result), 0x0235707C (the gong's step, the same shape). The set's block [this+0x13C] (= this+0xC0): +0 the piece
// count (<= 8), +4 the pieces (uGameEffectModel), +0x24 the set's type, +0x25+i each piece's state. A sailing boat
// (state 6) runs the step machine, whose movers 0x02357854 (forward / back along z: speed up by 0.5 a frame, cruise at
// 20..24 a frame, slow down) and 0x02357D74 (to a waypoint, turning by 16-bit angles at +0xD40..+0xD48) count
// everything in frames and never read the frame time. Measured in quest 11510: ~155 units/s at 30 FPS, ~1465 at 120.
// The set's other handlers already use its frame step (+0xB4), and each frame the update asks every shown piece to be
// drawn (0x02376BB0 -> 0x023766F4 sets the unit's draw bit): running the whole update on a clock made the boats, gong
// and dragonator flicker (Matt, Cemu pack 2026-12-03). Status: verified in game 2026-12-03 (Matt, US windows at
// 30 / 60 / 120 FPS side by side in quest 11510: boats and gong alike, no flicker; headless ~400 units/s at all three).
// The gong's step 0x0235707C (state 5) is the same kind: a timer adding 1.0 a frame drives its swing angle (+0xD48)
// and its sounds (Matt: "gong still goes a little faster").
// The update runs every frame as it is; only those steps run on a 30 Hz clock: as soon as a tick's time has
// begun, once per tick (more at below 30 FPS, up to 4), not at all in between. The sailing boats' positions (+0x40) and
// angles (+0xD40..+0xD48) are blended between their last two ticks so they move smoothly, reaching the last tick when
// its time ends: at 30 FPS every frame is one tick shown as it is - exactly the original.
#include "desert_boats.h"
#include "game_addr.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>

#include "functions.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kBlock = 0x13C;  // uEffect053: its boat block
constexpr uint32_t kPos = 0x40;     // uCoord mPos
constexpr uint32_t kAngle = 0xD40;  // uGameEffectModel: 3 angles (u32, 16-bit values)
constexpr int kMaxBoats = 8;

struct Pose {
    float p[3]{};
    uint32_t a[3]{};
};

struct Boat {
    uint32_t obj = 0;
    uint32_t tick = 0;  // the tick that last stepped this boat (blended only while it is the latest)
    Pose prev, cur;     // before and after that tick
    Pose shown;         // what this frame left in the boat (a blend), valid while `blended`
    bool blended = false;
};

struct Set {
    uint32_t self = 0;
    float clock = 0;  // 30 FPS frames: <= 0 = how far the time is behind the last tick (-1 = at the one before)
    uint32_t tick = 0;  // ticks so far
    int ticks = 0;      // the step machine's runs this frame
    Boat boat[kMaxBoats];
};
Set g_set;  // the arena has one boat set; another instance starts over

bool guest_obj(uint32_t a) { return a >= 0x10000000u && a < 0x50000000u && (a & 3) == 0; }

// The block's boats, or 0 when there is no usable block.
int boats_of(const uint8_t* base, uint32_t self, uint32_t* objs) {
    const uint32_t blk = ppc::ld32(base, self + kBlock);
    if (!guest_obj(blk)) return 0;
    const int n = static_cast<int>(std::min<uint32_t>(ppc::ld32(base, blk), kMaxBoats));
    for (int k = 0; k < n; ++k) {
        objs[k] = ppc::ld32(base, blk + 4 + 4 * k);
        if (!guest_obj(objs[k])) objs[k] = 0;
    }
    return n;
}

Pose read_pose(const uint8_t* base, uint32_t obj) {
    Pose s;
    for (int j = 0; j < 3; ++j) {
        s.p[j] = ppc::ldf32(base, obj + kPos + 4 * j);
        s.a[j] = ppc::ld32(base, obj + kAngle + 4 * j);
    }
    return s;
}

void write_pose(uint8_t* base, uint32_t obj, const Pose& s) {
    for (int j = 0; j < 3; ++j) {
        ppc::stf32(base, obj + kPos + 4 * j, s.p[j]);
        ppc::st32(base, obj + kAngle + 4 * j, s.a[j]);
    }
}

// Puts each blended boat back at its last tick, keeping anything else moved it by since the blend.
void restore(uint8_t* base, uint32_t self) {
    uint32_t objs[kMaxBoats];
    const int n = boats_of(base, self, objs);
    for (int k = 0; k < kMaxBoats; ++k) {
        Boat& b = g_set.boat[k];
        if (!b.blended) continue;
        b.blended = false;
        if (k >= n || objs[k] != b.obj) continue;
        const Pose now = read_pose(base, b.obj);
        for (int j = 0; j < 3; ++j) {
            const float moved = now.p[j] - b.shown.p[j];
            b.cur.p[j] += moved;
            b.prev.p[j] += moved;
            const uint32_t turned = now.a[j] - b.shown.a[j];
            b.cur.a[j] += turned;
            b.prev.a[j] += turned;
        }
        write_pose(base, b.obj, b.cur);
    }
}

// An angle from `a` toward `b` by `f`: 16-bit values the short way round; others (the gong's swing is a signed 32-bit
// value) straight when they are close; anything else is not blended.
uint32_t blend_angle(uint32_t a, uint32_t b, float f) {
    if (a <= 0xFFFF && b <= 0xFFFF) {
        const int d = static_cast<int16_t>(static_cast<uint16_t>(b - a));
        return static_cast<uint32_t>(static_cast<int>(a) + static_cast<int>(std::lround(d * f))) & 0xFFFF;
    }
    const int64_t d = static_cast<int64_t>(static_cast<int32_t>(b)) - static_cast<int32_t>(a);
    if (d < -0x8000 || d > 0x8000) return b;
    return static_cast<uint32_t>(static_cast<int32_t>(a) + static_cast<int32_t>(std::llround(d * f)));
}

PPC_FUNC(boat_set_move) {
    const uint32_t self = ctx.r[3];
    const float t = ppc::ldf32(base, self + 0x1C) * 0.5f;  // this frame, in 30 FPS frames
    if (g_set.self != self) {
        g_set = Set{};
        g_set.self = self;
    }
    restore(base, self);
    if (!std::isfinite(t) || t <= 0 || t > 50) {  // no usable frame time: one step, and no blend until the next tick
        g_set.clock = 0;
        g_set.ticks = 1;
        ++g_set.tick;
        for (Boat& b : g_set.boat) b.obj = 0;
        sub_02359AA4__orig(ctx, base);
        return;
    }
    g_set.clock += t;
    int ticks = 0;
    for (; g_set.clock > 1e-4f && ticks < 4; ++ticks) g_set.clock -= 1.0f;
    g_set.clock = std::clamp(g_set.clock, -1.0f, 0.0f);  // below ~8 FPS the boats fall behind rather than catch up
    g_set.ticks = ticks;
    if (ticks) ++g_set.tick;
    sub_02359AA4__orig(ctx, base);  // the set as it is; its step machine runs `ticks` times (boat_sail)

    // the sailing boats drawn between their last two ticks (f = 1: the last tick itself)
    const float f = 1.0f + g_set.clock;
    if (f >= 1.0f) return;  // the last tick as it is: the boats already stand there
    uint32_t objs[kMaxBoats];
    const int n = boats_of(base, self, objs);
    for (int k = 0; k < n; ++k) {
        Boat& b = g_set.boat[k];
        if (!b.obj || objs[k] != b.obj || b.tick != g_set.tick) continue;
        float d2 = 0;
        for (int j = 0; j < 3; ++j) d2 += (b.cur.p[j] - b.prev.p[j]) * (b.cur.p[j] - b.prev.p[j]);
        if (d2 > 400.0f * 400.0f) continue;  // placed somewhere new: no sweep across
        Pose s;
        for (int j = 0; j < 3; ++j) {
            s.p[j] = b.prev.p[j] + (b.cur.p[j] - b.prev.p[j]) * f;
            s.a[j] = blend_angle(b.prev.a[j], b.cur.a[j], f);
        }
        write_pose(base, b.obj, s);
        b.shown = s;
        b.blended = true;
    }
}

// A piece's per-frame step (a sailing boat's machine, the gong's): `ticks` runs (set by boat_set_move for this frame),
// recording the piece's pose around the last one for the blend.
void step_piece(ppc::Context& ctx, uint8_t* base, ppc::GuestFunction orig) {
    const uint32_t self = ctx.r[3], index = ctx.r[4];
    if (g_set.self != self || index >= static_cast<uint32_t>(kMaxBoats)) {  // not from the set's update: as it is
        orig(ctx, base);
        return;
    }
    uint32_t objs[kMaxBoats];
    const int n = boats_of(base, self, objs);
    const uint32_t obj = static_cast<int>(index) < n ? objs[index] : 0;
    Pose before;
    for (int k = 0; k < g_set.ticks; ++k) {
        if (k == g_set.ticks - 1 && obj) before = read_pose(base, obj);
        ctx.r[3] = self;
        ctx.r[4] = index;
        orig(ctx, base);
    }
    ctx.r[3] = 0;
    if (!g_set.ticks || !obj) return;
    Boat& b = g_set.boat[index];
    b.obj = obj;
    b.tick = g_set.tick;
    b.prev = before;
    b.cur = read_pose(base, obj);
}

PPC_FUNC(boat_sail) { step_piece(ctx, base, &sub_02358624__orig); }
PPC_FUNC(gong_step) { step_piece(ctx, base, &sub_0235707C__orig); }

}  // namespace

void register_desert_boats() {
    ppc::set_override(G(0x02359AA4), &boat_set_move);
    ppc::set_override(G(0x02358624), &boat_sail);
    ppc::set_override(G(0x0235707C), &gong_step);
}

}  // namespace mh3u::game
