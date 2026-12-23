// Ultrawide: the game drawn wider than 16:9 instead of with bars at the sides. A port of the workspace's MH3U
// Ultrawide graphic pack for Cemu (mh3u-revival graphic_packs/MH3U_Ultrawide, built by build/ultrawide/build_pack.py,
// tested there on US / EU / JP): the same patches, as hooks inside game functions (config/hooks.txt,
// config/jp/hooks.txt) instead of code caves. The renderer makes the TV-sized render targets `k` times wider
// (gfx::set_widescreen; after Cha-Cha-Plus's widescreen, SilversRayGA/Cha-Cha-Plus c22c4534). k = the screen's
// aspect / 16:9; the game still works in 1920 x 1080.
//
// - Camera: sCamera's viewport update (0x02BA0238) sets each camera's aspect (uCamera +0x38) = viewport width /
//   height, `fdivs f11` at 0x02BA0474. Times k: the vertical framing stays, the sides show more.
// - HUD canvas: the uID setup gives each TV layout (rGUI +0x70) a 1920-wide canvas (`li r0, 0x780` at 0x0228CAF4);
//   it becomes 1920 k, so the GUI draw's scale (viewport / canvas) squeezes the layout to its own shape.
// - HUD place: the GUI draw (after `fmuls f29, f29, f12` at 0x02A7220C, TV layouts only; r28 = the uGUI) adds an x
//   offset (f31): layouts in kSides go to the left (0) or right (twice the centring offset) screen edge, the rest
//   is centred (960 (1 - 1 / k)). Layouts in kRegions move only their pieces inside an area (the minimap, the button
//   hints, the chat's right half): the draw notes the area, the piece hooks below add the shift.
// - ID sprites (the in-quest status block, the lines and frames of many menus) map 1920 pixels to the screen as
//   x / 960 - 1 (after `fsubs f6, f9, f31` at 0x025E2450, r27 = the screen's draw context, r31 = the corner, r9 its
//   number): squeezed about the centre by 1 / k on the TV. Corner 0 decides for its quad from all four raw x: a
//   sprite as wide as the 16:9 screen (the dark layer behind dialogs) keeps full width; with the in-quest priorities
//   (context +0x1B8: 5 with a negative unit offset x at the caller's frame + 0x10, or 7 ending left of x 760) it
//   goes to the left edge, the HP and stamina bars there 1.5 times as long (bar_scale).
// - Name tags and speech bubbles: each projects a point and places it on a fixed 1920-wide canvas, which the squeeze
//   pulled toward the centre. The projected x is widened by k: over hunters in a quest (uIDCockpitAbovehead,
//   0x025F2F30), in the hall and over NPCs (uIDLobbyNpcMsg, 0x026A8F30), over teammates and Cha-Cha (uIDCockpitSign,
//   0x026181CC / 0x02618994; drawn in uIDCockpitMess's layout, which sits at the left edge, so these add the centring
//   offset back).
// - Full-screen pieces (loading covers, quest clear, backdrops, dark overlays): a polygon / texture / texture set as
//   wide as the 16:9 layout and centred on it is drawn with its matrix's x column scaled by k about x 960 (after the
//   draws' `addi r4, rObj, 0x10` = the piece's matrix: 0x02AFB53C, 0x02AFC748, 0x02AFDC60), from a copy. Text
//   (0x02B00C44) only takes the region shift.
// - The rounds left in the bowgun scope (heavy bowgun siege mode) are text slot 3 of uIDCockpitMess's layout (left
//   edge), but belong in the scope's frame, which stays centred: that slot's text gets the centring offset back. The
//   cockpit's texts are cGUIInstMessage objects, which upload their matrix themselves (0x02AE8908), not in 0x02B00C44.
#include "widescreen.h"
#include "game_addr.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <set>
#include <string>

#include "functions.h"
#include "guest_memory.h"

namespace mh3u::game {
namespace {

// the hook sites (config/hooks.txt, config/jp/hooks.txt: the instruction each hook runs after)
constexpr uint32_t kAspect = V(0x02BA0474, 0x02B9FDAC);    // fdivs f11, f11, f13   (camera aspect)
constexpr uint32_t kCanvas = V(0x0228CAF4, 0x0228CACC);    // li r0, 0x780          (TV layout canvas width)
constexpr uint32_t kHud = V(0x02A7220C, 0x02A71B44);       // fmuls f29, f29, f12   (GUI draw scale; f31 = x)
constexpr uint32_t kSprite = V(0x025E2450, 0x025E27D0);    // fsubs f6, f9, f31     (ID sprite x / 960 - 1)
constexpr uint32_t kTag = V(0x025F2F30, 0x025F32B0);       // fmadds f7, f10, f12, f0   (above-head tag x/w + 1)
constexpr uint32_t kNpc = V(0x026A8F30, 0x026A9234);       // fadds f9, f7, f12     (hall tag / NPC bubble x + 1)
constexpr uint32_t kSignA = V(0x026181CC, 0x0261854C);     // fmadds f7, f6, f3, f12    (quest tag x/w + 1)
constexpr uint32_t kSignB = V(0x02618994, 0x02618D14);     // fmadds f11, f0, f6, f12   (quest tag x/w + 1)
constexpr uint32_t kFullPoly = V(0x02AFB53C, 0x02AFAE74);  // addi r4, r30, 0x10    (cGUIObjPolygon draw: its matrix)
constexpr uint32_t kFullTex = V(0x02AFC748, 0x02AFC080);   // addi r4, r27, 0x10    (cGUIObjTexture draw)
constexpr uint32_t kFullTset = V(0x02AFDC60, 0x02AFD598);  // addi r4, r29, 0x10    (cGUIObjTextureSet draw)
constexpr uint32_t kFullMsg = V(0x02B00C44, 0x02B0057C);   // addi r4, r30, 0x10    (cGUIObjMessage draw)
constexpr uint32_t kInstMsg = V(0x02AE8908, 0x02AE8240);   // addi r4, r28, 0x10    (cGUIInstMessage draw)

// Layouts at a screen edge, by the uGUI's vptr (US: the DTI vtable + 0x18; JP: build_pack.py's port_vptr).
struct Side {
    uint32_t vptr;
    bool right;
};
constexpr uint32_t kMess = V(0x100535F4, 0x1005349C);  // uIDCockpitMess
constexpr Side kSides[] = {
    {V(0x10052D20, 0x10052BC8), true},   // uIDCockpitItem: item bar (bottom right)
    {V(0x10050284, 0x1005012C), true},   // uIDCockpit: bow coating / bowgun ammo panel (left of the item bar)
    {V(0x10054F54, 0x10054DFC), true},   // the monster icon left of the minimap (uIDCockpitMain +0x2F0, no DTI name)
    {V(0x1005D1BC, 0x1005D05C), false},  // uIDLobbyDest: village / hall button prompts (top left)
    {kMess, false},                      // uIDCockpitMess: names on the party plates (top left), tags over hunters
    {V(0x10055CE4, 0x10055B8C), false},  // uIDCommonChat: chat window (bottom left)
    {V(0x100600B4, 0x1005FF5C), true},   // uIDLobbyPlayerList: hall player list (bottom right)
};
// Layouts whose pieces move only inside an area (by the piece's centre); `edges` = how many centring offsets right.
struct Region {
    uint32_t vptr;
    float x_min, y_min, y_max;
    int edges;
};
constexpr float kAny = 100000.0f;
constexpr Region kRegions[] = {
    {V(0x10054BE8, 0x10054A90), 1480, -kAny, 540, 1},   // uIDCockpitSign: the minimap's icons (top right)
    {V(0x10053F6C, 0x10053E14), 1480, -kAny, 540, 1},   // uIDCockpitMap: the minimap (its loading-screen map stays)
    {V(0x10055824, 0x100556CC), 1200, 860, kAny, 1},    // uIDCommonBG: button hints (bottom right); menu bars stay
    {V(0x10055CE4, 0x10055B8C), 1000, -kAny, kAny, 2},  // uIDCommonChat: quick shouts + chat hints (from left to right)
};

std::atomic<float> g_k{1.0f};
float k() { return g_k.load(std::memory_order_relaxed); }

// the area the layout being drawn moves (kHud sets it for the piece hooks; zero = none)
struct Area {
    float x_min = 0, y_min = 0, y_max = 0, shift = 0;
};
thread_local Area g_area;
// what puts a piece of the layout being drawn back in the centre (layout x; 0 for a centred layout), for overlays
thread_local float g_centre_back = 0.0f;
thread_local bool g_overlay = false;
// uIDCockpitMess's text slot 3, the rounds left in the scope (a cGUIInstMessage; 0 = another layout is being drawn)
thread_local uint32_t g_scope_text = 0;
// corner 0 of an ID sprite's quad decides its factor and shift for corners 1..3
thread_local float g_spr_factor = 1.0f, g_spr_shift = 0.0f;
// the stretched copy of a piece's matrix the draw uploads (guest memory)
thread_local uint32_t g_matrix = 0;

// MH3U_UW_PROBE=1: log each distinct sprite / piece drawn on the TV (x range, owner), for finding what to widen
const bool g_probe = [] {
    char* v = nullptr;
    size_t n = 0;
    const bool on = _dupenv_s(&v, &n, "MH3U_UW_PROBE") == 0 && v && v[0] == '1';
    std::free(v);
    return on;
}();
thread_local uint32_t g_layout = 0;  // the vptr of the TV layout being drawn (hud_place)
void probe(const char* fmt, ...) {
    static std::mutex m;
    static std::set<std::string> seen;
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    std::lock_guard g(m);
    if (seen.size() < 4000 && seen.insert(line).second) std::printf("uwprobe %s\n", line);
}

void set_single(ppc::Context& ctx, int fr, double v) { ctx.f[fr].ps0 = ctx.f[fr].ps1 = ppc::round_single(v); }
float squeeze() { return 1.0f / k(); }  // the HUD's x scale: 1920 / canvas width
// The HP and stamina bars on a wide screen (user 2026-12-04: 1.5 times as long): 1.5 from 21:9 (k 4/3) on, less in
// between so a full bar stays clear of the minimap on a screen a little wider than 16:9. Their start (layout x).
constexpr float kBarX0 = 180.0f;
float bar_scale() { return 1.0f + 0.5f * std::min(1.0f, (k() - 1.0f) * 3.0f); }
float centring() { return 960.0f * (1.0f - squeeze()); }  // in screen pixels (1920 wide)

PPC_FUNC(camera_aspect) {
    if (k() != 1.0f) set_single(ctx, 11, ctx.f[11].ps0 * k());
}

PPC_FUNC(hud_canvas) {
    if (k() != 1.0f) ctx.r[0] = static_cast<uint32_t>(std::lround(1920.0 * k()));
}

PPC_FUNC(hud_place) {
    if (k() == 1.0f) return;
    const uint32_t vptr = ppc::ld32(base, ctx.r[28]);
    g_layout = vptr;
    if (g_probe) probe("layout %08x gui %08x x %.0f", vptr, ctx.r[28], ctx.f[31].ps0);
    float off = centring();
    g_centre_back = 0.0f;
    for (const Side& s : kSides)
        if (s.vptr == vptr) {
            off = s.right ? 2.0f * centring() : 0.0f;
            g_centre_back = (s.right ? -960.0f : 960.0f) * (k() - 1.0f);  // the layout draws x at off + x / k
        }
    set_single(ctx, 31, ctx.f[31].ps0 + off);
    const uint32_t texts = vptr == kMess ? ppc::ld32(base, ctx.r[28] + 0xF8) : 0;  // the layout's text slots
    g_scope_text = texts ? ppc::ld32(base, texts + 4 * 3) : 0;
    g_area = {};
    for (const Region& r : kRegions)
        if (r.vptr == vptr) g_area = {r.x_min, r.y_min, r.y_max, static_cast<float>(r.edges) * 960.0f * (k() - 1.0f)};
}

PPC_FUNC(sprite_x) {
    if (k() == 1.0f) return;
    const uint32_t dc = ctx.r[27];
    if (((ppc::ld32(base, dc + 0x1BC) >> 26) & 0x1F) != 0) return;  // not the TV
    if (ctx.r[9] == 0) {
        const uint32_t c = ctx.r[31];
        float lo = ppc::ldf32(base, c), hi = lo;
        for (uint32_t i = 1; i < 4; ++i) {
            const float x = ppc::ldf32(base, c + 64 * i);
            lo = std::min(lo, x), hi = std::max(hi, x);
        }
        const float s = squeeze();
        float factor = s, shift = 0.0f;
        const uint32_t prio = ppc::ld32(base, dc + 0x1B8) & 0x07FFFFFF;
        const int32_t offset = static_cast<int32_t>(ppc::ld32(base, ppc::ld32(base, ctx.r[1]) + 0x10));  // unit x (f32 bits)
        if (prio == 7 && hi <= 760.0f) shift = -(1.0f - s);  // the digits by the clock
        // the status block (clock, bars, sharpness, gauges) to the left edge; not the panel at the bottom left that opens
        // with the field menu (unit offset -86: the Moga Hunt Log frame), whose texts are uIDCommonFrame's (centred,
        // with the help box under the menu)
        constexpr int32_t kMenuPanel = static_cast<int32_t>(0xC2AC0000);  // -86.0f
        if (prio == 5 && offset < 0 && offset != kMenuPanel) {
            shift = -(1.0f - s);
            // the HP and stamina bars, longer (bar_scale): their frames (rows at y 25 / 50: a left cap ending at x 180,
            // the body from x 180, an end cap) and fills (y 38 / 60, from x 180). Bodies and fills stretch from x 180,
            // end caps move with the body's end, the left caps stay. The layout x goes to kBarX0 + (x - kBarX0) ss +
            // move before the squeeze to the left edge.
            const float y = ppc::ldf32(base, c + 4), b = bar_scale();
            if (b != 1.0f && y >= 18.0f && y < 66.0f && lo >= 145.0f && hi > kBarX0 + 2.0f) {
                const bool frame_row = y < 32.0f || (y >= 46.0f && y < 56.0f);
                const bool cap = frame_row && lo > kBarX0 + 2.0f;
                const float ss = cap ? 1.0f : b, move = cap ? (lo - kBarX0) * (b - 1.0f) : 0.0f;
                factor = s * ss;
                shift = s * (ss - 1.0f + (kBarX0 * (1.0f - ss) + move) / 960.0f) - (1.0f - s);
            }
        }
        if (prio == 5 && offset == 0) {
            // the aim overlay (crosshair, the bowgun scope) stays centred, except: the scope's guide lines, which run to
            // the 16:9 edges, run to the screen's (their outer piece stretched: the edge end to the screen edge, the
            // inner end where the squeeze puts it), and pieces past the 16:9 edges (the zoom arrows sliding in) stay
            // past the screen's
            const float l = lo / 960.0f - 1.0f, r = hi / 960.0f - 1.0f;
            if (hi <= 0.0f) {
                shift = -(1.0f - s);
            } else if (lo >= 1920.0f) {
                shift = 1.0f - s;
            } else if (std::fabs(lo) <= 1.0f && hi < 960.0f) {
                factor = (r * s + 1.0f) / (r + 1.0f);
                shift = factor - 1.0f;
            } else if (std::fabs(hi - 1920.0f) <= 1.0f && lo > 960.0f) {
                factor = (1.0f - l * s) / (1.0f - l);
                shift = 1.0f - factor;
            }
        }
        const bool full = hi - lo >= 1900.0f && std::fabs(hi + lo - 1920.0f) <= 128.0f;
        g_spr_factor = full ? 1.0f : factor;
        g_spr_shift = full ? 0.0f : shift;
        if (g_probe)
            probe("sprite prio %u off %d x %.0f..%.0f y %.0f dc %08x", prio,
                  static_cast<int32_t>(ppc::ld32(base, ppc::ld32(base, ctx.r[1]) + 0x10)), lo, hi,
                  ppc::ldf32(base, c + 4), dc);
    }
    set_single(ctx, 6, std::fma(ctx.f[6].ps0, static_cast<double>(g_spr_factor), static_cast<double>(g_spr_shift)));
}

PPC_FUNC(tag_x) {  // f7 = x/w x k x f12 + f0
    if (k() != 1.0f) set_single(ctx, 7, std::fma(ppc::round_single(ctx.f[10].ps0 * k()), ctx.f[12].ps0, ctx.f[0].ps0));
}

PPC_FUNC(npc_x) {  // f9 = x k + 1
    if (k() != 1.0f) set_single(ctx, 9, std::fma(ctx.f[7].ps0, static_cast<double>(k()), ctx.f[12].ps0));
}

// the tags over teammates sit in uIDCockpitMess's layout (left edge): the centring offset back, as a fraction of 960
// (the value is x/w + 1, later x 0.5 x 1920)
float tag_shift() { return (1.0f - squeeze()) / squeeze(); }

PPC_FUNC(sign_a_x) {  // f7 = x/w k f3 + f12
    if (k() != 1.0f)
        set_single(ctx, 7, ppc::round_single(std::fma(ppc::round_single(ctx.f[6].ps0 * k()), ctx.f[3].ps0, ctx.f[12].ps0)) + tag_shift());
}

PPC_FUNC(sign_b_x) {  // f11 = x/w k f6 + f12
    if (k() != 1.0f)
        set_single(ctx, 11, ppc::round_single(std::fma(ppc::round_single(ctx.f[0].ps0 * k()), ctx.f[6].ps0, ctx.f[12].ps0)) + tag_shift());
}

float area_shift(float x, float y) {
    return x >= g_area.x_min && y >= g_area.y_min && y <= g_area.y_max ? g_area.shift : 0.0f;
}

// r4 = a piece's matrix (object + 0x10; 4x4 row-major, x translation at [12]): the draw gets a stretched copy.
// centre = move it from its layout's place at a screen edge back to the centre.
void piece(ppc::Context& ctx, uint8_t* base, bool stretch, bool centre = false) {
    if (k() == 1.0f) return;
    const uint32_t m = ctx.r[4];
    float s = 1.0f;
    const float m00 = ppc::ldf32(base, m), tx = ppc::ldf32(base, m + 0x30), ty = ppc::ldf32(base, m + 0x34);
    float cx = tx;
    if (stretch) {
        // the local rect [0, w] / [-w/2, w/2] / [-w, 0] by the h-anchor bits (object +0xA0 >> 28), w = object +0xC0
        static constexpr float kAnchor[4] = {0.5f, 0.0f, -0.5f, 100000000.0f};
        const float w = ppc::ldf32(base, m + 0xB0);
        cx = std::fma(m00, w * kAnchor[(ppc::ld32(base, m + 0x90) >> 28) & 3], tx);
        if (std::fabs(m00 * w) >= 1900.0f && std::fabs(cx - 960.0f) <= 64.0f) s = k();
        if (g_probe)
            probe("piece layout %08x obj %08x cx %.0f w %.0f (m00 %.2f size %.0f anchor %u) y %.0f", g_layout,
                  ppc::ld32(base, m - 0x10), cx, m00 * w, m00, w, (ppc::ld32(base, m + 0x90) >> 28) & 3, ty);
    } else if (g_probe) {
        probe("text layout %08x obj %08x x %.0f y %.0f%s", g_layout, ppc::ld32(base, m - 0x10), tx, ty,
              centre ? " (scope)" : "");
    }
    const float shift = g_overlay || centre ? g_centre_back : area_shift(cx, ty);
    if (s == 1.0f && shift == 0.0f) return;
    if (!g_matrix)
        if (core::GuestMemory* gm = core::GuestMemory::current()) g_matrix = gm->alloc_hle(64, 16);
    if (!g_matrix) return;
    for (uint32_t i = 0; i < 16; ++i) {
        float v = ppc::ldf32(base, m + 4 * i);
        if (i == 0 || i == 4 || i == 8) v *= s;
        if (i == 12) v = (v - 960.0f) * s + 960.0f + shift;
        ppc::stf32(base, g_matrix + 4 * i, v);
    }
    ctx.r[4] = g_matrix;
}

PPC_FUNC(full_piece) { piece(ctx, base, true); }
PPC_FUNC(full_msg) { piece(ctx, base, false); }
PPC_FUNC(inst_msg) {  // r28 = the text object; only the scope's rounds move
    if (g_scope_text != 0 && ctx.r[28] == g_scope_text) piece(ctx, base, false, true);
}

}  // namespace

void set_widescreen(float factor) {
    g_k.store(std::clamp(std::isfinite(factor) ? factor : 1.0f, 1.0f, kMaxWide));
    if (k() != 1.0f) std::printf("widescreen: %.3f x 16:9 (HUD canvas %ld wide)\n", k(), std::lround(1920.0 * k()));
}
float widescreen() { return k(); }
void set_overlay(bool on) { g_overlay = on; }

float aspect_factor(const std::string& setting, int width, int height) {
    if (setting == "21:9") return 64.0f / 27.0f / (16.0f / 9.0f);  // 2560x1080 (3440x1440 is 43:18, close)
    if (setting != "auto" || width <= 0 || height <= 0) return 1.0f;
    const float f = static_cast<float>(width) / static_cast<float>(height) / (16.0f / 9.0f);
    return f < 1.01f ? 1.0f : std::min(f, kMaxWide);  // a wider screen: the widest 21:9 picture, bars at the sides
}

void register_widescreen() {
    ppc::set_hook(kAspect, &camera_aspect);
    ppc::set_hook(kCanvas, &hud_canvas);
    ppc::set_hook(kHud, &hud_place);
    ppc::set_hook(kSprite, &sprite_x);
    ppc::set_hook(kTag, &tag_x);
    ppc::set_hook(kNpc, &npc_x);
    ppc::set_hook(kSignA, &sign_a_x);
    ppc::set_hook(kSignB, &sign_b_x);
    ppc::set_hook(kFullPoly, &full_piece);
    ppc::set_hook(kFullTex, &full_piece);
    ppc::set_hook(kFullTset, &full_piece);
    ppc::set_hook(kFullMsg, &full_msg);
    ppc::set_hook(kInstMsg, &inst_msg);
}

}  // namespace mh3u::game
