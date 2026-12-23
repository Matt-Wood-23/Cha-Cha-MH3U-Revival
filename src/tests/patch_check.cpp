// Offline verification tool for compiled Cemu patch sets (Loc Lac, both US v32 and JP v96).
// Prints every patched code site (original word, patched word, owning function, variant symbol),
// verifies that with the mod OFF the original code paths and guest memory are untouched, verifies
// that with the mod ON the variants, caves, presets, static data writes, post-ctor facility/NPC
// table fixups, and override layering all work, and proves ON -> OFF -> ON restores every byte.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "functions.h"
#include "guest_memory.h"
#include "loader.h"
#include "loclac.h"
#include "mods.h"
#include "patch_runtime.h"
#include "patch_set.h"
#include "ppc_context.h"

extern const mh3u::ppc::FunctionEntry kFunctionTable[];
extern const size_t kFunctionCount;

namespace stdfs = std::filesystem;
using namespace mh3u;

namespace {

int g_failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);        \
            ++g_failures;                                                      \
        }                                                                      \
    } while (0)

bool in_function_table(uint32_t addr) {
    size_t lo = 0, hi = kFunctionCount;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (kFunctionTable[mid].addr < addr) lo = mid + 1;
        else hi = mid;
    }
    return lo < kFunctionCount && kFunctionTable[lo].addr == addr && kFunctionTable[lo].fn != nullptr;
}

bool read_cave_u32(const ppc::PatchSet& ps, uint32_t addr, uint32_t& out) {
    if (addr < ps.cave_base || addr - ps.cave_base + 4 > ps.cave_size) return false;
    const size_t o = static_cast<size_t>(addr - ps.cave_base);
    out = (uint32_t{ps.cave_bytes[o]} << 24) | (uint32_t{ps.cave_bytes[o + 1]} << 16) |
          (uint32_t{ps.cave_bytes[o + 2]} << 8) | uint32_t{ps.cave_bytes[o + 3]};
    return true;
}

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

// Extracts (hi << 16) + s16(lo) from a `lis rD, hi; <op> rT, lo(rD)` pair in the cave.
bool decode_lis_dform(const ppc::PatchSet& ps, uint32_t pc, uint32_t expect_op2, uint32_t& out_addr) {
    uint32_t w0 = 0, w1 = 0;
    if (!read_cave_u32(ps, pc, w0) || !read_cave_u32(ps, pc + 4, w1)) return false;
    const uint32_t op0 = w0 >> 26, rA0 = (w0 >> 16) & 0x1Fu, rD0 = (w0 >> 21) & 0x1Fu;
    const uint32_t op1 = w1 >> 26, rA1 = (w1 >> 16) & 0x1Fu;
    if (op0 != 15u || rA0 != 0u || op1 != expect_op2 || rA1 != rD0) return false;
    out_addr = ((w0 & 0xFFFFu) << 16) + static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(w1 & 0xFFFFu)));
    return true;
}

// Finds the final `lis; stw; blr` target and the `.data` `lis; addi` copy source inside `_llNpcFix`.
void inspect_npc_fix(const ppc::PatchSet& ps, uint32_t fix_addr, uint32_t& fac_list_src, uint32_t& fac_list_ptr) {
    fac_list_src = 0;
    fac_list_ptr = 0;
    for (uint32_t pc = fix_addr; pc + 4 <= ps.cave_base + ps.cave_size; pc += 4) {
        uint32_t w = 0;
        if (!read_cave_u32(ps, pc, w)) break;
        if (w == 0x4E800020u) {
            if (pc >= fix_addr + 8) decode_lis_dform(ps, pc - 8, 36u, fac_list_ptr);  // stw
            break;
        }
        uint32_t candidate = 0;
        if (!fac_list_src && decode_lis_dform(ps, pc, 14u, candidate) && candidate >= 0x10000000u)  // addi
            fac_list_src = candidate;
    }
}

bool map_rpx(core::GuestMemory& mem, const stdfs::path& repo) {
#if MH3U_JP
    const stdfs::path rpx_path = repo / "extracted" / "0005000e10104d00_v96" / "code" / "MH3G_Cafe.rpx";
#else
    const stdfs::path code_dir = repo / "extracted" / "0005000e10118300_v32" / "code";
    stdfs::path rpx_path = code_dir / "MH3G_Cafe_US.rpx";
    if (!stdfs::exists(rpx_path)) rpx_path = code_dir / "MH3G_Cafe_US.elf";
#endif
    std::ifstream in(rpx_path, std::ios::binary);
    if (!in) return false;
    std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), {});
    std::string err;
    auto img = recomp::load_image(raw, &err);
    if (!img) {
        std::printf("FAIL load_image(%s): %s\n", rpx_path.string().c_str(), err.c_str());
        ++g_failures;
        return false;
    }
    for (const auto& s : img->elf.sections) {
        if (s.addr == 0 || s.addr >= core::layout::kImportBase || s.size == 0) continue;
        if (s.type != 1 && s.type != 8) continue;
        if (!mem.commit(s.addr, s.size)) return false;
        if (!s.data.empty()) std::memcpy(mem.base() + s.addr, s.data.data(), s.data.size());
    }
    std::printf("\nmapped executable: %s\n", rpx_path.string().c_str());
    return true;
}

int g_override_hits = 0;
PPC_FUNC(test_override_furn_remove) {
    (void)ctx;
    (void)base;
    ++g_override_hits;
}

}  // namespace

int main(int argc, char** argv) {
    size_t patch_set_count = 0;
    ppc::all_patch_sets(&patch_set_count);
    if (kFunctionCount == 0 || patch_set_count == 0) {
        std::printf("skipped: generated without dump or patch sets\n");
        return 77;
    }

    const stdfs::path repo = argc > 1 ? stdfs::path(argv[1]) : stdfs::path(".");
    const ppc::PatchSet* ps = ppc::find_patch_set("loclac");
    CHECK(ps != nullptr);
    if (!ps) return 1;

    // Count standalone cave functions emitted into kFunctionTable within [cave_base, cave_base + cave_size).
    std::vector<const ppc::FunctionEntry*> cave_fns;
    for (size_t i = 0; i < kFunctionCount; ++i) {
        const uint32_t a = kFunctionTable[i].addr;
        if (a >= ps->cave_base && a < ps->cave_base + ps->cave_size) cave_fns.push_back(&kFunctionTable[i]);
    }

    // 1. Metadata and Mod table checks (DLC > Mods only, default off).
#if MH3U_JP
    constexpr const char* kBuildLabel = "JP v96";
#else
    constexpr const char* kBuildLabel = "US v32";
#endif
    std::printf("=== Patch set: %s (%s) ===\n", ps->name, kBuildLabel);
    std::printf("cave=0x%08X..0x%08X (%u bytes) sites=%zu data_writes=%zu cave_fns=%zu labels=%zu\n",
                ps->cave_base, ps->cave_base + ps->cave_size, ps->cave_size, ps->site_count,
                ps->data_write_count, cave_fns.size(), ps->label_count);
    CHECK(ps->cave_base == core::layout::kPatchCaveBase);
    CHECK(ps->cave_base + ps->cave_size <= core::layout::kPatchCaveEnd);
    CHECK(ps->site_count == 66);
    CHECK(ps->data_write_count == 297);
    CHECK(cave_fns.size() == 13);

    CHECK(std::strcmp(game::mod_info(game::Mod::LocLac).key, "loclac") == 0);
    CHECK(!game::mod_info(game::Mod::LocLac).default_on);
    CHECK(!game::mod_info(game::Mod::LocLac).in_game);
    CHECK(!game::mod_enabled(game::Mod::LocLac));
    for (int m = 0; m < static_cast<int>(game::Mod::Count); ++m) {
        const auto mod = static_cast<game::Mod>(m);
        if (mod != game::Mod::LocLac) CHECK(game::mod_info(mod).in_game);
    }
    CHECK(game::loclac_night_mode() == 0 && game::loclac_sandstorm() == 0);
    game::set_loclac_night_mode(-1);
    CHECK(game::loclac_night_mode() == 0);
    game::set_loclac_night_mode(99);
    CHECK(game::loclac_night_mode() == 3);
    game::set_loclac_night_mode(0);
    game::set_loclac_sandstorm(5);
    CHECK(game::loclac_sandstorm() == 1);
    game::set_loclac_sandstorm(0);
    CHECK(game::loclac_sandstorm() == 0);

#if !MH3U_JP
    // The MH3G Exclusive Gear patch set (gear3g.cpp): 47 recipes of 5 words, 3 model-guard words, 5 jump-table cases.
    const ppc::PatchSet* gear = ppc::find_patch_set("gear3g");
    CHECK(gear != nullptr);
    if (gear) {
        CHECK(gear->site_count == 8);
        CHECK(gear->data_write_count == 47 * 5);
        CHECK(gear->cave_size == 0);
        bool loader_model = false;  // `li r5, 1` before the armor loader's call
        for (size_t i = 0; i < gear->site_count; ++i) {
            CHECK(gear->sites[i].orig_word != gear->sites[i].patched_word);
            if (gear->sites[i].site_addr == 0x0287444Cu) loader_model = gear->sites[i].orig_word == 0x38A00001u;
        }
        CHECK(loader_model);
    }
    // its weapons: 7 recipes (37 words the West has at 0), 4 model compares, 9 jump-table cases
    const ppc::PatchSet* weapons = ppc::find_patch_set("gear3g_weapons");
    CHECK(weapons != nullptr);
    if (weapons) CHECK(weapons->site_count == 13 && weapons->data_write_count == 37 && weapons->cave_size == 0);
    // MH3G Weapon Looks: the model byte of 21 weapon records, no code
    const ppc::PatchSet* looks = ppc::find_patch_set("gear3g_looks");
    CHECK(looks != nullptr);
    if (looks) CHECK(looks->site_count == 0 && looks->data_write_count == 21 && looks->cave_size == 0);
    CHECK(!game::mod_info(game::Mod::WeaponLooks).default_on);
    // both patch FUN_0221EDD8, and only the first active set's copy of a function runs: the weapons' comes first and has
    // all of the armor's changes to it
    if (gear && weapons) {
        size_t count = 0, gear_at = 0, weapons_at = 0;
        const ppc::PatchSet* const* sets = ppc::all_patch_sets(&count);
        for (size_t i = 0; i < count; ++i) {
            if (sets[i] == gear) gear_at = i;
            if (sets[i] == weapons) weapons_at = i;
        }
        CHECK(weapons_at < gear_at);
        for (size_t i = 0; i < gear->site_count; ++i) {
            bool shared = false, same = false;
            for (size_t j = 0; j < weapons->site_count; ++j) {
                shared |= weapons->sites[j].fn_entry == gear->sites[i].fn_entry;
                same |= weapons->sites[j].site_addr == gear->sites[i].site_addr &&
                        weapons->sites[j].patched_word == gear->sites[i].patched_word;
            }
            CHECK(!shared || same);
        }
    }
#endif

    // 2. Print and verify all 66 patched code sites.
    std::printf("\n=== Patched code sites (%zu) ===\n", ps->site_count);
    for (size_t i = 0; i < ps->site_count; ++i) {
        const ppc::PatchSiteInfo& s = ps->sites[i];
        std::printf("  [%2zu] site=0x%08X  orig=0x%08X  patch=0x%08X  fn=%s  variant=%s\n",
                    i, s.site_addr, s.orig_word, s.patched_word, s.fn_name, s.variant_name);
        CHECK(s.orig_word != s.patched_word);
        CHECK(s.orig_fn != nullptr);
        CHECK(s.variant_fn != nullptr);
        CHECK(s.orig_fn != s.variant_fn);
        CHECK(in_function_table(s.fn_entry));
    }

    // Verify all standalone cave functions in kFunctionTable.
    std::printf("\n=== Standalone cave functions (%zu) ===\n", cave_fns.size());
    for (size_t i = 0; i < cave_fns.size(); ++i) {
        const uint32_t a = cave_fns[i]->addr;
        const char* label = "(unlabelled)";
        for (size_t j = 0; j < ps->label_count; ++j)
            if (ps->labels[j].addr == a) {
                label = ps->labels[j].name;
                break;
            }
        std::printf("  [%2zu] 0x%08X  %s\n", i, a, label);
        CHECK(cave_fns[i]->fn != nullptr);
    }

    // 3. Map real RPX/ELF sections + scratch stack/HLE into GuestMemory.
    core::GuestMemory mem;
    const bool have_rpx = map_rpx(mem, repo);
    CHECK(have_rpx);
    if (!have_rpx) {
        std::printf("skipped: could not map RPX/ELF from %s\n", repo.string().c_str());
        return 77;
    }
    CHECK(mem.commit(core::layout::kStackBase, 0x00100000));
    CHECK(mem.commit(core::layout::kHleBase, 0x00100000));
    uint8_t* const base = mem.base();

    // Record unmodified ELF/RPX words for every static data write.
    std::vector<uint32_t> elf_orig_data(ps->data_write_count);
    for (size_t i = 0; i < ps->data_write_count; ++i)
        elf_orig_data[i] = ppc::ld32(base, ps->data_writes[i].addr);

    // Derive build-specific addresses directly from the compiled patch set (works identically on US and JP).
    const uint32_t npc_fix_addr = ppc::find_patch_label(*ps, "_llNpcFix");
    const uint32_t npc_table_addr = ppc::find_patch_label(*ps, "_llNpcTable");
    const uint32_t fac_list1_addr = ppc::find_patch_label(*ps, "_llFacList1");
    const uint32_t night_mode_addr = ppc::find_patch_label(*ps, "_llNightMode");
    const uint32_t sand_addr = ppc::find_patch_label(*ps, "_llSand");
    const uint32_t sky_state_addr = ppc::find_patch_label(*ps, "_llNight");
    const uint32_t bgm_cave_addr = ppc::find_patch_label(*ps, "_llBgm");
    const uint32_t cam_planes_addr = ppc::find_patch_label(*ps, "_llCamPlanes");
    const uint32_t cam_far_addr = ppc::find_patch_label(*ps, "_llCamK");
    const uint32_t talk_cond_addr = ppc::find_patch_label(*ps, "_llTalkCond");
    const uint32_t talk_pick_addr = ppc::find_patch_label(*ps, "_llTalkPick");
    const uint32_t furn_range_cave = ppc::find_patch_label(*ps, "_llFurnRange");
    const uint32_t furn_m7_cave = ppc::find_patch_label(*ps, "_llFurnM7");
    const uint32_t house_menu_addr = ppc::find_patch_label(*ps, "_llHouseMenu");
    const uint32_t house_menu_a = ppc::find_patch_label(*ps, "_llHouseMenuA");
    const uint32_t house_menu_b = ppc::find_patch_label(*ps, "_llHouseMenuB");
    CHECK(npc_fix_addr && npc_table_addr && fac_list1_addr && night_mode_addr && sand_addr && sky_state_addr);
    CHECK(bgm_cave_addr && cam_planes_addr && cam_far_addr && talk_cond_addr && talk_pick_addr);
    CHECK(furn_range_cave && furn_m7_cave && house_menu_addr && house_menu_a && house_menu_b);
    CHECK(house_menu_b == house_menu_a + 0x14u);

    const uint32_t fac_ctor = find_branch_owner(*ps, npc_fix_addr);
    const uint32_t furn_range_fn = find_branch_owner(*ps, furn_range_cave);
    const uint32_t bgm_fn = find_branch_owner(*ps, bgm_cave_addr);
    const uint32_t furn_remove_fn = find_branch_owner(*ps, furn_m7_cave);
    uint32_t fac_list_src = 0, fac_list_ptr = 0, s_lobby_ptr_addr = 0;
    inspect_npc_fix(*ps, npc_fix_addr, fac_list_src, fac_list_ptr);
    CHECK(decode_lis_dform(*ps, furn_range_cave, 32u, s_lobby_ptr_addr));  // lis r12, hi; lwz r12, lo(r12)
    uint32_t lbz_stage_w = 0, lbz_area_w = 0;
    CHECK(read_cave_u32(*ps, furn_range_cave + 16, lbz_stage_w) && (lbz_stage_w >> 26) == 34u);
    CHECK(read_cave_u32(*ps, furn_range_cave + 28, lbz_area_w) && (lbz_area_w >> 26) == 34u);
    const uint32_t lobby_stage_off = lbz_stage_w & 0xFFFFu;
    const uint32_t lobby_area_off = lbz_area_w & 0xFFFFu;

    CHECK(fac_ctor && fac_list_src && fac_list_ptr && s_lobby_ptr_addr);
    CHECK(furn_range_fn && bgm_fn && furn_remove_fn);
    std::printf("resolved from patch set: ctor=0x%08X fac_ptr=0x%08X fac_src=0x%08X sLobby=0x%08X(+0x%X/+0x%X) "
                "furn_range=0x%08X bgm=0x%08X override_overlap=0x%08X\n",
                fac_ctor, fac_list_ptr, fac_list_src, s_lobby_ptr_addr, lobby_stage_off, lobby_area_off,
                furn_range_fn, bgm_fn, furn_remove_fn);

    // Seed vanilla post-ctor state for the facility ctor: fac_list_ptr points to fac_list_src,
    // and the 168 facility words hold distinct recognizable vanilla values.
    ppc::st32(base, fac_list_ptr, fac_list_src);
    for (uint32_t i = 0; i < 168; ++i) ppc::st32(base, fac_list_src + i * 4, 0x56000000u | i);

    // Parse expected (addr, word) pairs from pristine cave bytes for _llNpcTable.
    std::vector<std::pair<uint32_t, uint32_t>> npc_expected;
    std::vector<uint32_t> npc_orig;
    {
        size_t off = static_cast<size_t>(npc_table_addr - ps->cave_base);
        while (off + 8 <= ps->cave_size) {
            const uint32_t a = (uint32_t{ps->cave_bytes[off]} << 24) | (uint32_t{ps->cave_bytes[off + 1]} << 16) |
                               (uint32_t{ps->cave_bytes[off + 2]} << 8) | uint32_t{ps->cave_bytes[off + 3]};
            if (a == 0) break;
            const uint32_t w = (uint32_t{ps->cave_bytes[off + 4]} << 24) | (uint32_t{ps->cave_bytes[off + 5]} << 16) |
                               (uint32_t{ps->cave_bytes[off + 6]} << 8) | uint32_t{ps->cave_bytes[off + 7]};
            npc_expected.emplace_back(a, w);
            npc_orig.push_back(ppc::ld32(base, a));
            off += 8;
        }
    }
    CHECK(npc_expected.size() == 202);

    // Initialize PatchRuntime (mod OFF).
    game::PatchRuntime rt;
    CHECK(rt.init(ps, mem));
    CHECK(rt.register_post_ctor(fac_ctor, "_llNpcFix", "_llNpcTable", {fac_list_ptr}));
    rt.capture_post_ctor_snapshots();

    // 4. Verify MOD OFF: memory untouched and original code paths execute.
    CHECK(!rt.active());
    CHECK(!ppc::patch_enabled("loclac"));
    for (size_t i = 0; i < ps->data_write_count; ++i)
        CHECK(ppc::ld32(base, ps->data_writes[i].addr) == elf_orig_data[i]);
    for (size_t i = 0; i < npc_expected.size(); ++i)
        CHECK(ppc::ld32(base, npc_expected[i].first) == npc_orig[i]);
    CHECK(ppc::ld32(base, fac_list_ptr) == fac_list_src);

    const uint32_t stack_top = core::layout::kStackBase + 0x00080000;
    const uint32_t lobby_obj = mem.alloc_hle(0x6000, 16);
    const uint32_t out_first = mem.alloc_hle(4, 4);
    const uint32_t out_count = mem.alloc_hle(4, 4);
    const uint32_t bgm_bank = mem.alloc_hle(0x100, 16);
    const uint32_t bgm_entry = mem.alloc_hle(0x100, 16);
    const uint32_t cam_obj = mem.alloc_hle(0x80, 16);
    const uint32_t npc_obj = mem.alloc_hle(0x20, 16);

    auto call_furn_range = [&](uint8_t& first, uint8_t& count) {
        ppc::st32(base, s_lobby_ptr_addr, lobby_obj);
        base[lobby_obj + lobby_stage_off] = 27;  // stage 27 (Port Tanzia / Loc Lac)
        base[lobby_obj + lobby_area_off] = 1;    // area 1 (private room)
        base[out_first] = 0xAA;
        base[out_count] = 0xBB;
        ppc::Context ctx{};
        ctx.r[1] = stack_top;
        ctx.r[3] = lobby_obj;
        ctx.r[4] = 99;  // outside vanilla Moga room range 1..7 -> vanilla returns (0, 0)
        ctx.r[5] = out_first;
        ctx.r[6] = out_count;
        ppc::call_indirect(ctx, base, furn_range_fn);
        first = base[out_first];
        count = base[out_count];
    };

    auto call_bgm_lookup = [&](uint32_t& out_track, uint32_t& out_ptr) -> uint32_t {
        std::memset(base + bgm_bank, 0, 0x100);
        std::memset(base + bgm_entry, 0, 0x100);
        ppc::st32(base, bgm_bank + 0x64, 1);           // entry count
        ppc::st32(base, bgm_bank + 0x68, bgm_entry);   // entries ptr
        ppc::st32(base, bgm_bank + 0x84, 0x50000000u); // track descriptor base
        ppc::st32(base, bgm_bank + 0x88, 19);          // lobby bank ID
        ppc::st32(base, bgm_bank + 0xB0, 0);           // linear scan
        ppc::st16(base, bgm_entry + 0x00, 60);         // Tanzia BGM cue 60
        ppc::st32(base, bgm_entry + 0x5C, 0x11111111u);
        ppc::st32(base, bgm_entry + 0x88, 0x22222222u);
        ppc::Context ctx{};
        ctx.r[1] = stack_top;
        ctx.r[3] = bgm_bank;
        ctx.r[4] = 60;
        ppc::call_indirect(ctx, base, bgm_fn);
        out_track = ppc::ld32(base, bgm_entry + 0x5C);
        out_ptr = ppc::ld32(base, bgm_entry + 0x88);
        return ctx.r[3];
    };

    {
        uint8_t f = 0, c = 0;
        call_furn_range(f, c);
        CHECK(f == 0 && c == 0);

        uint32_t trk = 0, ptr = 0;
        const uint32_t ret = call_bgm_lookup(trk, ptr);
        CHECK(ret == bgm_entry && trk == 0x11111111u && ptr == 0x22222222u);
        std::printf("\n[OFF] furn_range(0x%08X) -> (%u, %u), bgm(0x%08X) -> track=0x%08X (unmodified original paths)\n",
                    furn_range_fn, f, c, bgm_fn, trk);
    }

    // 5. Switch Loc Lac ON and verify data writes, post-ctor fixups, presets, caves, and variants.
    rt.set_preset("nightMode", 2);
    rt.set_preset("sandstorm", 1);
    rt.set_active(true);

    CHECK(rt.active());
    CHECK(ppc::patch_enabled("loclac"));
    CHECK(ppc::ld32(base, night_mode_addr) == 2u);
    CHECK(ppc::ld32(base, sand_addr) == 1u);
    CHECK(ppc::patch_preset("loclac", "nightMode") == 2u);
    CHECK(ppc::patch_preset("loclac", "sandstorm") == 1u);

    // Check all 297 static data writes.
    for (size_t i = 0; i < ps->data_write_count; ++i)
        CHECK(ppc::ld32(base, ps->data_writes[i].addr) == ps->data_writes[i].word);

    // Check all 202 _llNpcTable writes + 168-word facility copy + fac_list_ptr repoint.
    for (size_t i = 0; i < npc_expected.size(); ++i)
        CHECK(ppc::ld32(base, npc_expected[i].first) == npc_expected[i].second);
    CHECK(ppc::ld32(base, fac_list_ptr) == fac_list1_addr);
    for (uint32_t i = 0; i < 168; ++i)
        CHECK(ppc::ld32(base, fac_list1_addr + i * 4) == ppc::ld32(base, fac_list_src + i * 4));

    // Execute patched furn_range -> (9, 8) + cave chunk copy.
    {
        uint8_t f = 0, c = 0;
        call_furn_range(f, c);
        CHECK(f == 9 && c == 8);
        std::printf("[ON ] furn_range(0x%08X) -> (%u, %u)\n", furn_range_fn, f, c);
    }

    // Execute wrapper trampoline bgm_fn -> _llBgm -> _llBgmOrig for day/night/sandstorm.
    for (const auto [sky, expected_track] : std::initializer_list<std::pair<uint8_t, uint32_t>>{
             {uint8_t{0}, 5u}, {uint8_t{1}, 17u}, {uint8_t{2}, 18u}}) {
        base[sky_state_addr] = sky;
        uint32_t trk = 0, ptr = 0;
        const uint32_t ret = call_bgm_lookup(trk, ptr);
        CHECK(ret == bgm_entry);
        CHECK(trk == expected_track);
        CHECK(ptr == 0x50000000u + expected_track * 96u);
    }
    std::printf("[ON ] bgm wrapper trampoline(0x%08X) -> tracks 5 (day) / 17 (night) / 18 (sandstorm)\n", bgm_fn);

    // Execute _llTalkCond & _llTalkPick with sandstorm=1 vs sandstorm=0 (runtime $preset instruction immediates).
    {
        base[npc_obj + 2] = 27;
        auto run_talk = [&](uint32_t sand, uint32_t& cond_out, uint32_t& pick_out) {
            rt.set_preset("sandstorm", sand);
            ppc::Context c1{};
            c1.r[1] = stack_top;
            c1.r[29] = 0x80000000u;
            c1.r[30] = 1;
            ppc::call_indirect(c1, base, talk_cond_addr);
            cond_out = c1.r[3];

            ppc::Context c2{};
            c2.r[1] = stack_top;
            c2.r[0] = 2;
            c2.r[25] = 1;
            c2.r[27] = 5;
            c2.r[30] = npc_obj;
            ppc::call_indirect(c2, base, talk_pick_addr);
            pick_out = c2.r[11];
        };
        uint32_t c_on = 99, p_on = 99, c_off = 99, p_off = 99;
        run_talk(1, c_on, p_on);
        run_talk(0, c_off, p_off);
        CHECK(c_on == 1 && p_on == 0);
        CHECK(c_off == 0 && p_off == 3);
        std::printf("[ON ] _llTalkCond/_llTalkPick runtime $sandstorm: on=(%u,%u) off=(%u,%u)\n",
                    c_on, p_on, c_off, p_off);
    }

    // Execute _llCamPlanes (enter stage 27 -> far plane replaced, leave to stage 26 -> restored).
    {
        const float orig_far = 5000.0f;
        const float loclac_far = ppc::ldf32(base, cam_far_addr);
        ppc::stf32(base, cam_obj + 0x30, orig_far);
        ppc::Context ctx{};
        ctx.r[1] = stack_top;
        ctx.r[3] = cam_obj;
        ctx.r[4] = 27;
        ppc::call_indirect(ctx, base, cam_planes_addr);
        CHECK(std::fabs(ppc::ldf32(base, cam_obj + 0x30) - loclac_far) < 1e-3f);
        ctx.r[4] = 26;
        ppc::call_indirect(ctx, base, cam_planes_addr);
        CHECK(std::fabs(ppc::ldf32(base, cam_obj + 0x30) - orig_far) < 1e-3f);
        std::printf("[ON ] _llCamPlanes: enter stage 27 -> %.1f, leave to 26 -> %.1f\n", loclac_far, orig_far);
    }

    // Execute _llHouseMenu (stage 27 -> _llHouseMenuA/B, stage 26 -> unchanged).
    {
        ppc::Context ctx{};
        ctx.r[1] = stack_top;
        ctx.r[31] = lobby_obj;
        base[lobby_obj + lobby_stage_off] = 27;
        ctx.r[29] = 0x10170000u;
        ppc::call_indirect(ctx, base, house_menu_addr);
        CHECK(ctx.r[5] == house_menu_a);
        ctx.r[29] = 0x10170008u;
        ppc::call_indirect(ctx, base, house_menu_addr);
        CHECK(ctx.r[5] == house_menu_b);
        base[lobby_obj + lobby_stage_off] = 26;
        ctx.r[29] = 0x10170000u;
        ppc::call_indirect(ctx, base, house_menu_addr);
        CHECK(ctx.r[5] == 0x10170000u);
        std::printf("[ON ] _llHouseMenu: stage 27 -> 0x%08X / 0x%08X, stage 26 -> passthrough\n",
                    house_menu_a, house_menu_b);
    }

    // Check override overlap layering on furnishingRemoveStep (US 0x021C4304 / JP 0x021C4A2C).
    {
        g_override_hits = 0;
        ppc::set_override(furn_remove_fn, &test_override_furn_remove);
        ppc::Context ctx{};
        ppc::call_indirect(ctx, base, furn_remove_fn);
        CHECK(g_override_hits == 1);
        ppc::set_override(furn_remove_fn, nullptr);
        std::printf("[ON ] override overlap 0x%08X: Cha-Cha override intercepts above __orig patch dispatcher\n",
                    furn_remove_fn);
    }

    // 6. Toggle OFF and verify bit-for-bit restoration of ALL 297 static writes + 202+1 post-ctor words.
    rt.set_active(false);
    CHECK(!rt.active());
    CHECK(!ppc::patch_enabled("loclac"));
    for (size_t i = 0; i < ps->data_write_count; ++i)
        CHECK(ppc::ld32(base, ps->data_writes[i].addr) == elf_orig_data[i]);
    for (size_t i = 0; i < npc_expected.size(); ++i)
        CHECK(ppc::ld32(base, npc_expected[i].first) == npc_orig[i]);
    CHECK(ppc::ld32(base, fac_list_ptr) == fac_list_src);
    {
        uint8_t f = 0, c = 0;
        call_furn_range(f, c);
        CHECK(f == 0 && c == 0);
        uint32_t trk = 0, ptr = 0;
        const uint32_t ret = call_bgm_lookup(trk, ptr);
        CHECK(ret == bgm_entry && trk == 0x11111111u && ptr == 0x22222222u);
    }
    std::printf("[OFF] toggled off: all 297 static writes + 202 NPC/facility words + 0x%08X restored bit-for-bit\n",
                fac_list_ptr);

    // 7. Toggle back ON and verify re-application.
    rt.set_preset("nightMode", 3);
    rt.set_preset("sandstorm", 0);
    rt.set_active(true);
    CHECK(rt.active() && ppc::patch_enabled("loclac"));
    CHECK(ppc::ld32(base, night_mode_addr) == 3u && ppc::ld32(base, sand_addr) == 0u);
    for (size_t i = 0; i < ps->data_write_count; ++i)
        CHECK(ppc::ld32(base, ps->data_writes[i].addr) == ps->data_writes[i].word);
    for (size_t i = 0; i < npc_expected.size(); ++i)
        CHECK(ppc::ld32(base, npc_expected[i].first) == npc_expected[i].second);
    CHECK(ppc::ld32(base, fac_list_ptr) == fac_list1_addr);
    {
        uint8_t f = 0, c = 0;
        call_furn_range(f, c);
        CHECK(f == 9 && c == 8);
    }
    rt.set_active(false);
    std::printf("[ON ] toggled back on and off cleanly\n");

    std::printf(g_failures ? "\n%d failure(s)\n" : "\nall patch checks passed\n", g_failures);
    return g_failures ? 1 : 0;
}
