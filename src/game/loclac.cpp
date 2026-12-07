#include "loclac.h"

#include <algorithm>
#include <atomic>
#include <cstdio>

#include "mods.h"
#include "patch_runtime.h"
#include "patch_set.h"

namespace mh3u::game {
namespace {

std::atomic<int> g_night_mode{0};
std::atomic<int> g_sandstorm{0};
PatchRuntime g_runtime;

bool read_cave_u32(const ppc::PatchSet& ps, uint32_t addr, uint32_t& out) {
    if (addr < ps.cave_base || addr - ps.cave_base + 4 > ps.cave_size) return false;
    const size_t o = static_cast<size_t>(addr - ps.cave_base);
    out = (uint32_t{ps.cave_bytes[o]} << 24) | (uint32_t{ps.cave_bytes[o + 1]} << 16) |
          (uint32_t{ps.cave_bytes[o + 2]} << 8) | uint32_t{ps.cave_bytes[o + 3]};
    return true;
}

// Finds the game function whose patched site performs an unconditional branch (`b target_addr`).
// Used to locate the facility boot constructor hooked by `b _llNpcFix` without hardcoding US/JP addresses.
uint32_t find_branch_owner(const ppc::PatchSet& ps, uint32_t target_addr) {
    for (size_t i = 0; i < ps.site_count; ++i) {
        const ppc::PatchSiteInfo& s = ps.sites[i];
        if ((s.patched_word & 0xFC000003u) != 0x48000000u) continue;
        int32_t disp = static_cast<int32_t>(s.patched_word & 0x03FFFFFCu);
        if (disp & 0x02000000) disp |= static_cast<int32_t>(0xFC000000u);
        if (s.site_addr + static_cast<uint32_t>(disp) == target_addr) return s.fn_entry;
    }
    return 0;
}

// Reads the Tanzia area-1 facility list pointer address written by `_llNpcFix`'s final
// `lis rD, hi; stw rS, disp(rD); blr` sequence (0x1022D56C on US, 0x1022D39C on JP).
uint32_t find_final_store_addr(const ppc::PatchSet& ps, uint32_t fn_addr) {
    uint32_t w_prev = 0, w_cur = 0;
    for (uint32_t pc = fn_addr; pc < ps.cave_base + ps.cave_size; pc += 4) {
        uint32_t w = 0;
        if (!read_cave_u32(ps, pc, w)) break;
        if (w == 0x4E800020u) {  // blr
            const uint32_t op_hi = w_prev >> 26, rA_hi = (w_prev >> 16) & 0x1Fu, rD_hi = (w_prev >> 21) & 0x1Fu;
            const uint32_t op_st = w_cur >> 26, rA_st = (w_cur >> 16) & 0x1Fu;
            if (op_hi == 15u && rA_hi == 0u && op_st == 36u && rA_st == rD_hi) {
                const uint32_t hi = (w_prev & 0xFFFFu) << 16;
                const int32_t lo = static_cast<int16_t>(w_cur & 0xFFFFu);
                return hi + static_cast<uint32_t>(lo);
            }
            break;
        }
        w_prev = w_cur;
        w_cur = w;
    }
    return 0;
}

// the release's content files (LocLacCity_0.2.0-beta.zip, MH3U_LocLac/content/...)
constexpr const char* kContentFiles[] = {
    "nativeCafe/arc/ID/ID_lb_eng.arc",        "nativeCafe/arc/ID/ID_lb_fre.arc",
    "nativeCafe/arc/ID/ID_lb_ger.arc",        "nativeCafe/arc/ID/ID_lb_ita.arc",
    "nativeCafe/arc/ID/ID_lb_jpn.arc",        "nativeCafe/arc/ID/ID_lb_spa.arc",
    "nativeCafe/arc/stage/m27/m27.arc",       "nativeCafe/arc/stage/m27/m27a00.arc",
    "nativeCafe/arc/stage/m27/m27a01.arc",    "nativeCafe/arc/stage/m27/m27n00.arc",
    "nativeCafe/arc/stage/m27/m27n01.arc",    "nativeCafe/arc/stage/m27/m27s00.arc",
    "nativeCafe/arc/stage/m27/m27s01.arc",    "nativeCafe/arc/stage/m27/m27t00.arc",
    "nativeCafe/arc/stage/m27/m27t01.arc",    "nativeCafe/sound/bgm/lobby/lobby.stqr",
    "nativeCafe/sound/bgm/lobby/wav/ML_H_NIGHT.dspw", "nativeCafe/sound/bgm/lobby/wav/ML_H_SHINE.dspw",
    "nativeCafe/sound/bgm/lobby/wav/ML_H_WHALE.dspw",
};

}  // namespace

std::filesystem::path find_loclac_content(const std::filesystem::path& mods_dir) {
    namespace stdfs = std::filesystem;
    const stdfs::path candidates[] = {mods_dir / "loclac" / "content", mods_dir / "loclac" / "MH3U_LocLac" / "content",
                                      mods_dir / "MH3U_LocLac" / "content"};
    constexpr size_t kTotal = sizeof(kContentFiles) / sizeof(kContentFiles[0]);
    const stdfs::path* best = nullptr;
    size_t best_found = 0;
    const char* best_missing = nullptr;
    for (const stdfs::path& dir : candidates) {
        std::error_code ec;
        if (!stdfs::is_directory(dir, ec)) continue;
        size_t found = 0;
        const char* missing = nullptr;
        for (const char* f : kContentFiles) {
            if (stdfs::is_regular_file(dir / f, ec)) ++found;
            else if (!missing) missing = f;
        }
        if (found == kTotal) {
            std::printf("loclac content: %s\n", dir.string().c_str());
            return dir;
        }
        if (!best || found > best_found) best = &dir, best_found = found, best_missing = missing;
    }
    if (best)
        std::printf("loclac: files missing in %s (%zu of %zu there, %s not): Loc Lac stays off\n",
                    best->string().c_str(), best_found, kTotal, best_missing);
    else
        std::printf("loclac: no content (the Loc Lac City zip extracted into %s): Loc Lac stays off\n",
                    mods_dir.string().c_str());
    return {};
}

int loclac_night_mode() { return g_night_mode.load(std::memory_order_relaxed); }

void set_loclac_night_mode(int mode) {
    const int clamped = std::clamp(mode, 0, 3);
    g_night_mode.store(clamped, std::memory_order_relaxed);
    if (g_runtime.initialized()) g_runtime.set_preset("nightMode", static_cast<uint32_t>(clamped));
}

int loclac_sandstorm() { return g_sandstorm.load(std::memory_order_relaxed); }

void set_loclac_sandstorm(int on) {
    const int clamped = on ? 1 : 0;
    g_sandstorm.store(clamped, std::memory_order_relaxed);
    if (g_runtime.initialized()) g_runtime.set_preset("sandstorm", static_cast<uint32_t>(clamped));
}

void register_loclac(core::GuestMemory& mem) {
    const ppc::PatchSet* ps = ppc::find_patch_set("loclac");
    if (!ps) return;
    if (!g_runtime.init(ps, mem)) return;

    const uint32_t fix_addr = ppc::find_patch_label(*ps, "_llNpcFix");
    const uint32_t ctor_addr = fix_addr ? find_branch_owner(*ps, fix_addr) : 0u;
    const uint32_t fac_list_ptr = fix_addr ? find_final_store_addr(*ps, fix_addr) : 0u;
    if (!ctor_addr || !fac_list_ptr) {
        std::fprintf(stderr, "loclac: could not resolve post-ctor hook from patch set (fix=0x%08X ctor=0x%08X ptr=0x%08X)\n",
                     fix_addr, ctor_addr, fac_list_ptr);
    } else {
        g_runtime.register_post_ctor(ctor_addr, "_llNpcFix", "_llNpcTable", {fac_list_ptr});
    }

    g_runtime.set_preset("nightMode", static_cast<uint32_t>(loclac_night_mode()));
    g_runtime.set_preset("sandstorm", static_cast<uint32_t>(loclac_sandstorm()));
    if (mod_enabled(Mod::LocLac)) {
        g_runtime.set_active(true);
        std::printf("loclac: enabled at boot (night_mode=%d, sandstorm=%d, cave=0x%08X, ctor=0x%08X, fac_ptr=0x%08X, %zu data writes, %zu code sites)\n",
                    loclac_night_mode(), loclac_sandstorm(), ps->cave_base, ctor_addr, fac_list_ptr,
                    ps->data_write_count, ps->site_count);
    }
}

void set_loclac_active(bool on) {
    if (!g_runtime.initialized()) return;
    g_runtime.set_preset("nightMode", static_cast<uint32_t>(loclac_night_mode()));
    g_runtime.set_preset("sandstorm", static_cast<uint32_t>(loclac_sandstorm()));
    g_runtime.set_active(on);
    if (on) {
        std::printf("loclac: enabled (night_mode=%d, sandstorm=%d)\n", loclac_night_mode(), loclac_sandstorm());
    } else {
        std::printf("loclac: disabled (original code paths and guest data restored)\n");
    }
}

}  // namespace mh3u::game
