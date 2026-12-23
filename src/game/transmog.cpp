// Transmog (a mod, mods.h): keep the look of one armor set while wearing another - on your hunter here and for
// the other hunters online. The look is picked at the item box: Manage Equipment > Transmog.
//
// Replaces: FUN_028745C8 setPartModel? (player r3, model part r4, model id r5, force r6), FUN_02874398
// armorUpdate? (player r3), FUN_0219A99C packProfile? (sUserData r3, out r4), FUN_021598C4 weaponModelOf? (sPlayer
// r3, weapon entry r4), FUN_02198BEC sUserData::canWear? (sUserData r3, hunter data r4, armor entry r5) and FUN_021F0E7C
// sLobby::boxMenuStep? (lobby r3; item_sets.cpp overrides the same step, but
// item sets are off since 2026-12-06 - were they back, their step must call transmog_box_before / _after and this
// one go). JP (2026-12-08): the same hooks and offsets (the functions word-identical or alike but for registers,
// sLobby and the high sUserData fields, hook_triage.py), but for the models US / EU stand in for: the JP game has
// every armor model armorUpdate loads as model 1 here, and every weapon model the US loader treats as missing.
//
// The hunter's armor (pad = [player + 0xE30]): block A pad+0x2F8 (stats) and block B pad+0x358 (what's worn), six
// 16-byte entries each (chest, arms, waist, legs, head, talisman; entry = type u8, ?, id u16, ...). The model is per
// model part (7 parts; part -> piece u8[7] at 0x1007DC88 = 0 1 2 3 4 255 5, so parts 0-4 are the five armor pieces):
// pad+0x3F4 + 4 x part = the model asked for, pad+0x3D8 + 4 x part = the one loaded, u16 pad+0x412 = parts whose model
// is to load, u16 pad+0x410 = pieces to copy B -> A. Equipping (FUN_02874628, also on every load) writes B, sets 0x410
// and asks setPartModel for model FUN_02159700(sPlayer, pad, entry). armorUpdate loads the asked-for models, copies
// 0x3F4 -> 0x3D8, and copies B -> A for every piece with a 0x410 bit whether or not its model loads - so a model
// asked for in place of the real one changes the look only: A, B, the save, defense, resistances and skills stay the
// real gear's.
//
// Here, while the mod is on and the hunter has a look:
//   - setPartModel for the local hunter's parts 0-4: the real gear's model (the model of the B entry) is swapped for
//     the look's. Any other model (as the game asks for in special cases) goes through.
//   - armorUpdate, after the original, for the local hunter: a part showing the real gear's model is asked for the
//     look's (catches models set while the hunter wasn't the local one yet, on loads). It also follows the mod's
//     switch: on with no look for this hunter = the armor now worn becomes the look; off with a look = the look is
//     dropped and the real models come back (so switching it off and on again, in the field menu's Mods page or the
//     title's Mods list, picks a new look).
//   - packProfile (what the other hunters build you from, online: equipped copies of the hunter data, sUserData+0x38
//     +0x28 weapon, +0x38 chest, +0x48 arms, +0x58 waist, +0x68 legs, +0x78 head; out +0x40 chest, +0x60 arms, +0x50
//     waist, +0x70 legs, +0x30 head): the look's entries go out in place of the worn armor's. They see the look from
//     the next profile they get (joining a room, a quest).
//   - the pigment: block A +4..+7 of each piece is the colour its model is drawn with (read every frame; seen on a
//     dyed chest 2026-11-29: writing A recolours it, B and the save copy don't) - armorUpdate writes the look's there.
//     Colour only: stats don't use those bytes.
//   - weapons: one weapon look per weapon type (picked like the armor, with a weapon of the type worn). The weapon's
//     model loads by class + model number (FUN_028464B0 -> slot 7, and 8 for two-part weapons, "weapon\%s\%s%03d");
//     the number comes from FUN_021598C4(sPlayer, entry), and only that call (return 0x02846514) and the quest sound
//     set-up's (0x0209A2A8: the loader loads the sound banks of the number it gets) get the look's, so the class -
//     motions, attacks - and anything else keyed on the number stay the real weapon's. The few numbers
//     the loader treats as missing (it then writes id 1 into the entry) are never handed to it. Online the look's
//     entry goes out as the weapon (profile +0x20), and the real one is in while your own hunter is rebuilt.
//   - the item box menu (the menu's step: transmog_box_before / _after around it): Manage Equipment (option 3,
//     entries Equip / View Talismans / Set Decorations / Reorder / Sell) gets a sixth entry, Transmog. The box
//     state machine (FUN_02201508) does nothing for entry 5, so choosing it becomes choosing Equip (entry 0, state
//     0xB, FUN_021F56FC mode 0) in pick mode: the real armor's equipped copies are kept, the screen begins from the
//     look (each look piece still in the box is its slot's equipped copy and box index meanwhile; the hunter keeps
//     the real gear on: blocks A / B, the stats, the profile), and each piece equipped in that screen shows as
//     itself. Back in the menu, the pieces changed there become the look and the real ones are equipped again (copy,
//     box index, FUN_02874628) - a weapon of another type or a talisman changed there changes nothing. Entry 5's
//     label and help are the next option's (Shop 429 "Equip a Set", Help 175), so they are ours (for the pop-up's
//     and the help box's lookups only) while the cursor is on Manage Equipment.
//   - Blademaster and Gunner armor alike can be a look, whatever weapon is worn: an armor record (FUN_02158D9C, 0x18
//     bytes) has the hunters it is for at +6 (1 male, 2 female, 4 Blademaster, 8 Gunner), and FUN_02198BEC answers 1 if
//     it has both bits of this hunter (FUN_02198BAC: the gender, the class of the weapon worn). It greys the box's
//     pieces out (FUN_026FDE44), refuses them (FUN_021F6A08) and takes worn ones off when the equipped copies are made
//     again (FUN_02198C5C). While a look is picked or coloured only the gender counts, so the pieces picked stay on
//     until the real gear comes back; at any other time it is the game's own.
//   - gear being tried on shows as itself, not as the look (user 2026-12-09): the Smithy, shops and Equipment Sets put
//     the piece under the cursor on the hunter (FUN_02874628 / FUN_02874580 with an entry of their own, e.g. 0x02208080)
//     and leave the equipped copies (sUserData +0x60) alone, so in a village or port a worn piece that isn't the
//     equipped one is a try-on. A piece put on in the box's own Equip screen shows as itself until that screen closes.
//   - Change Appearance > Change Armor Pigment (option 4, entry 5; states 0x1B pieces, 0x1F colour picker) colours the
//     equipped copies, their box entries and block B: with a look, it colours the look instead (user 2026-12-08: the
//     layer's colour could not be changed). The look's pieces still in the box are the equipped copies while it is
//     open, as for a pick (a look piece that is the real piece is coloured as it is); Transmog leaves block A's colour
//     to the editor meanwhile, and back in the menu the colours set there become the look's, the real gear back with
//     its own.
// The looks are kept per hunter name in a file beside the save: "<name>=<entry hex>:<model>," x 5 (chest, arms,
// waist, legs, head).
#include "transmog.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

#include "functions.h"
#include "game_addr.h"
#include "gear3g.h"
#include "guest_memory.h"
#include "mods.h"
#include "text_trace.h"

namespace mh3u::game {
namespace {

constexpr uint32_t kSPlayer = G(0x10314B80), kSGame = G(0x101FDB9C), kSUserData = G(0x10315F50);  // ::mpInstance
constexpr uint32_t kPad = 0xE30, kBlockA = 0x2F8, kBlockB = 0x358, kLoaded = 0x3D8, kPending = 0x412;
constexpr uint32_t kHunter = 0x38, kName = 3;  // sUserData +0x38: the hunter data; its name at +3
constexpr uint32_t kSeat = 0x4B;               // sGame +0x4B: the local hunter's seat
constexpr int kPieces = 5;                     // chest, arms, waist, legs, head (= model parts 0-4)
constexpr uint32_t kProfileOut[kPieces] = {0x40, 0x60, 0x50, 0x70, 0x30};
constexpr uint32_t kProfileWeapon = 0x20;
// Online the profile carries the real gear (so the others' status pages show it); a piece with a look is marked:
// u16 +0xE = 0x8000 | the look's id (0 = no piece), and for armor the dye (+4..+7) is the look's. +0xE..+0xF are 0
// in every armor and weapon entry the game makes (~2000 in a well-played save); the game reads the marked
// entry as the real piece, a Cha-Cha with this code shows the look from the mark.
constexpr uint32_t kMark = 0xE;
constexpr uint16_t kMarked = 0x8000;
constexpr uint32_t kWorn = 0x70;       // sUserData +0x70: the equipped armor copies (hunter data +0x38), chest first
constexpr uint32_t kWornIndex = 0xD2;  // sUserData +0xD2: their box indices (u16 each), chest first
constexpr uint32_t kBox = 0x1160;      // sUserData +0x1160: the equipment box, 1000 x 16 bytes (save payload +0x112C)
constexpr int kBoxSize = 1000;
constexpr uint32_t kWearers = 6;       // armor record +6: who it is for (bits; 4 Blademaster, 8 Gunner too)
constexpr uint8_t kMale = 1, kFemale = 2;
constexpr uint32_t kScene = 0x48;         // sGame +0x48: 0 the start menu, 1 a quest, 2 a village or port
constexpr uint32_t kSLobby = G(0x103147A0);
constexpr uint8_t kEquipOpen = 0xB;       // the item box menu's state (lobby + kMenu) in the Equip screen

// the item box menu: lobby +0x6F10 = +0 state (u8: 2 the menu, 0xB Equip), +6 option, +8 entry, +0xA level (0
// options, 1 entries), +0xE entry count; entries per option u16[] 0x10170F30 (item_sets.cpp)
constexpr uint32_t kMenu = Lobby(0x6F10), kCounts = G(0x10170F30);
constexpr uint16_t kManage = 3, kManageEntries = 5, kEntry = 5;  // Manage Equipment; Transmog = its entry 5
constexpr uint16_t kAppearance = 4, kPigment = 5;                  // Change Appearance; Change Armor Pigment = entry 5
constexpr uint32_t kLabel = 429, kHelpText = 175;  // Shop / Help text entry 5 of Manage Equipment reads
constexpr uint32_t kLabelCaller = G(0x02688248);   // the entries pop-up's label lookup (FUN_02687D38)
constexpr uint32_t kHelpCaller = G(0x026508C4);    // the box menu's help lookup (FUN_02650890)

// armorUpdate loads these models as model 1 (FUN_02874398: 0x40, 0xC8-0xCE, 0xD0; the JP game's armorUpdate has
// them all, and so has this one with the MH3G Exclusive Gear mod on)
bool has_collab_models() {
#if MH3U_JP
    return true;
#else
    return mod_enabled(Mod::ExclusiveGear);
#endif
}
uint32_t loads_as(uint32_t m) { return !has_collab_models() && (m == 0x40 || (m >= 0xC8 && m <= 0xCE) || m == 0xD0) ? 1 : m; }

// sUserData +0x60: the equipped copies, 16 bytes each - weapon, chest, arms, waist, legs, head, talisman (kWorn =
// chest); +0xD0: their box indices (u16 each)
constexpr uint32_t kEquipped = 0x60, kEquippedIndex = 0xD0;
constexpr int kSlots = 7;
constexpr uint32_t kWeaponBit = 1u << 5, kTalismanBit = 1u << 6;  // touched bits: armor piece p = bit p
uint32_t slot_bit(int s) { return s == 0 ? kWeaponBit : s == 6 ? kTalismanBit : 1u << (s - 1); }

// the weapon (pad): +0x3B8 the one worn, +0x3C8 the next (FUN_02874580(player, entry) writes it and sets u16
// +0x414; armorUpdate moves it to +0x3B8 and loads its model, FUN_028464B0, which asks FUN_021598C4(sPlayer, entry)
// for the model number here first; its first call returns to +0x64 in both games, 0x02846514 in US)
constexpr uint32_t kWeaponWorn = 0x3B8, kWeaponNext = 0x3C8, kModelLookup = G(0x028464B0) + 0x64;
// FUN_0209A1F4 (the sound set-up) asks FUN_021598C4 for the number whose sound banks it attaches: return +0xB4 in both
// games (0x0209A2A8 in US)
constexpr uint32_t kSoundLookup = G(0x0209A1F4) + 0xB4;
bool is_weapon(uint8_t type) { return type >= 7 && type <= 19 && type != 12; }
bool has_collab_weapons() {
#if MH3U_JP
    return true;
#else
    return gear3g_weapons();
#endif
}
// models FUN_028464B0 treats as missing (it sets the entry's id to 1 and asks again): never handed to it (the JP
// game's loader has them all, and so has this one with the MH3G Exclusive Gear mod's weapon files)
bool missing_model(uint8_t type, uint32_t m) {
    return !has_collab_weapons() && ((type == 7 && m == 0x37) || (type == 14 && (m == 0x2E || m == 0x2F)) ||
                        ((type == 9 || type == 18) && m == 0x33));
}

struct Weapon {
    std::array<uint8_t, 16> entry{};
    uint32_t model = 0;
};
struct Look {
    std::array<std::array<uint8_t, 16>, kPieces> entry{};
    std::array<uint32_t, kPieces> model{};
    std::map<uint8_t, Weapon> weapons;  // by weapon type: shown while a weapon of that type is worn
};

std::filesystem::path g_file;
std::mutex g_m;  // g_looks: the profile is packed on the network's thread too
std::map<std::string, Look> g_looks;
bool g_debug = false;  // MH3U_TRANSMOG_DEBUG: the hooks' calls and block A / B changes in the console
uint32_t g_dbg_a = 0, g_dbg_b = 0;

// Picking a look (Manage Equipment > Transmog), game thread only
struct Pick {
    bool on = false;
    uint32_t menu = 0, player = 0;
    std::array<std::array<uint8_t, 16>, kSlots> entry{};  // the real gear's equipped copies when it began
    std::array<uint16_t, kSlots> index{};                 // and their box indices
    std::array<std::array<uint8_t, 16>, kSlots> start{};  // the copies the Equip screen began with
    uint32_t shown = 0;                                   // slots whose copy is a look piece meanwhile (slot_bit)
    uint32_t touched = 0;                                 // pieces equipped since (slot_bit)
    uint8_t state = 0;                                    // the box menu's state last seen (debug)
    bool pigment = false;  // Change Armor Pigment on the look's pieces, not a pick
    uint32_t edits = 0;    // pigment: armor pieces whose colour set there is the look's (piece bits)
};
Pick g_pick;
// while picking, the real gear's copies (weapon .. talisman) for the profile, packed on the network's thread (g_m)
std::optional<std::array<std::array<uint8_t, 16>, kSlots>> g_pick_real;
bool g_texts_ours = false;  // Shop 429 / Help 175 are Transmog's

uint32_t local_player(uint8_t* base) {
    const uint32_t sp = ppc::ld32(base, kSPlayer), game = ppc::ld32(base, kSGame);
    if (!sp || !game) return 0;
    const int seat = static_cast<int8_t>(base[game + kSeat]);
    return seat >= 0 && seat < 8 ? ppc::ld32(base, sp + 0x40 + 4 * static_cast<uint32_t>(seat)) : 0;
}

void debug_blocks(uint8_t* base, uint32_t player, const char* where, uint32_t lr) {
    if (!g_debug || player != local_player(base)) return;
    const uint32_t pad = ppc::ld32(base, player + kPad);
    if (!pad) return;
    const uint32_t a = ppc::ld32(base, pad + 0x2F8), b = ppc::ld32(base, pad + kBlockB);
    if (a == g_dbg_a && b == g_dbg_b) return;
    g_dbg_a = a, g_dbg_b = b;
    std::printf("transmog dbg: %s lr %08X player %08X A0 %08X B0 %08X 410 %04X 412 %04X\n", where, lr, player, a, b,
                ppc::ld16(base, pad + 0x410), ppc::ld16(base, pad + kPending));
}

std::string hunter_name(uint8_t* base) {
    const uint32_t ud = ppc::ld32(base, kSUserData);
    std::string name;
    for (uint32_t i = 0; ud && i < 24; ++i) {
        const uint8_t c = ppc::ld8(base, ud + kHunter + kName + i);
        if (!c) break;
        name += static_cast<char>(c);
    }
    return name.empty() ? std::string("hunter") : name;
}

// the current hunter's look, if it has one
std::optional<Look> look(uint8_t* base) {
    const std::string name = hunter_name(base);
    std::lock_guard g(g_m);
    const auto it = g_looks.find(name);
    return it == g_looks.end() ? std::nullopt : std::optional<Look>(it->second);
}

// the model the game asks for for an armor entry (FUN_02159700(sPlayer, pad, entry))
uint32_t model_of(ppc::Context& ctx, uint8_t* base, uint32_t pad, uint32_t entry) {
    const ppc::Context saved = ctx;
    ctx.r[3] = ppc::ld32(base, kSPlayer), ctx.r[4] = pad, ctx.r[5] = entry;
    sub_02159700(ctx, base);
    const uint32_t m = ctx.r[3];
    ctx = saved;
    return m;
}

void ask_model(ppc::Context& ctx, uint8_t* base, uint32_t player, uint32_t part, uint32_t model) {
    const ppc::Context saved = ctx;
    ctx.r[3] = player, ctx.r[4] = part, ctx.r[5] = model, ctx.r[6] = 0;
    sub_028745C8__orig(ctx, base);
    ctx = saved;
}

void load_file() {
    std::ifstream f(g_file);
    for (std::string line; std::getline(f, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.rfind('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        Look l;
        int n = 0;
        // "<entry hex>:<model>" -> entry, model (false if malformed)
        const auto field = [](const std::string& e, std::array<uint8_t, 16>& entry, uint32_t& model) {
            if (e.size() < 34 || e[32] != ':') return false;
            for (int b = 0; b < 16; ++b) {
                unsigned v = 0;
                if (sscanf_s(e.c_str() + 2 * b, "%2x", &v) != 1) return false;
                entry[b] = static_cast<uint8_t>(v);
            }
            unsigned m = 0;
            if (sscanf_s(e.c_str() + 33, "%u", &m) != 1) return false;
            model = m;
            return true;
        };
        std::stringstream ss(line.substr(eq + 1));
        for (std::string e; std::getline(ss, e, ',');) {
            if (n < kPieces) {
                if (!field(e, l.entry[n], l.model[n])) break;
                ++n;
            } else if (Weapon w; e.size() > 1 && e[0] == 'W' && field(e.substr(1), w.entry, w.model) && is_weapon(w.entry[0])) {
                l.weapons[w.entry[0]] = w;
            }
        }
        if (n == kPieces) g_looks[line.substr(0, eq)] = l;
    }
}

void save_file() {  // g_m held
    std::error_code ec;
    std::filesystem::create_directories(g_file.parent_path(), ec);
    std::ofstream f(g_file, std::ios::trunc);
    f << "# Cha-Cha Transmog (Mods): <hunter name>=<armor entry>:<model> for chest, arms, waist, legs, head,\n"
         "# then W<weapon entry>:<model number> for each weapon type with a look\n";
    const auto hex = [](const std::array<uint8_t, 16>& e) {
        char s[40];
        for (int b = 0; b < 16; ++b) std::snprintf(s + 2 * b, 3, "%02X", e[b]);
        return std::string(s);
    };
    for (const auto& [name, l] : g_looks) {
        f << name << '=';
        for (int p = 0; p < kPieces; ++p) f << (p ? "," : "") << hex(l.entry[p]) << ':' << l.model[p];
        for (const auto& [type, w] : l.weapons) f << ",W" << hex(w.entry) << ':' << w.model;
        f << '\n';
    }
}

void forget(const std::string& name) {
    std::lock_guard g(g_m);
    g_looks.erase(name);
    save_file();
}

// the armor now worn (block B) becomes the hunter's look (not an empty block: the hunter still being set up)
void take_look(ppc::Context& ctx, uint8_t* base, uint32_t pad) {
    Look l;
    bool any = false;
    for (int p = 0; p < kPieces; ++p) {
        const uint32_t e = pad + kBlockB + 16 * static_cast<uint32_t>(p);
        for (uint32_t b = 0; b < 16; ++b) l.entry[p][b] = ppc::ld8(base, e + b);
        l.model[p] = model_of(ctx, base, pad, e);
        any = any || l.entry[p][0] != 0;
    }
    if (!any) return;
    const std::string name = hunter_name(base);
    {
        std::lock_guard g(g_m);
        g_looks[name] = l;
        save_file();
    }
    std::printf("transmog: %s's look = models %u %u %u %u %u\n", name.c_str(), l.model[0], l.model[1], l.model[2],
                l.model[3], l.model[4]);
}

// FUN_02874628(player, entry): equips an armor entry as the item box does (B, the B -> A bit, the model)
void equip(ppc::Context& ctx, uint8_t* base, uint32_t player, uint32_t entry) {
    const ppc::Context saved = ctx;
    ctx.r[3] = player, ctx.r[4] = entry;
    sub_02874628(ctx, base);
    ctx = saved;
}

// FUN_02874580(player, entry): equips a weapon (its next entry and the change flag; armorUpdate does the rest)
void equip_weapon(ppc::Context& ctx, uint8_t* base, uint32_t player, uint32_t entry) {
    const ppc::Context saved = ctx;
    ctx.r[3] = player, ctx.r[4] = entry;
    sub_02874580(ctx, base);
    ctx = saved;
}

// the model number of a weapon entry (FUN_021598C4(sPlayer, entry), as the game has it)
uint32_t weapon_model_of(ppc::Context& ctx, uint8_t* base, uint32_t entry) {
    const ppc::Context saved = ctx;
    ctx.r[3] = ppc::ld32(base, kSPlayer), ctx.r[4] = entry;
    sub_021598C4__orig(ctx, base);
    const uint32_t m = ctx.r[3];
    ctx = saved;
    return m;
}

// the model of a look's weapon: the one it was picked with, or for a weapon MH3G Weapon Looks changes (gear3g.cpp) the one it
// has now - the switch or its files can be gone since
uint32_t look_model(ppc::Context& ctx, uint8_t* base, uint32_t entry, const Weapon& w) {
#if !MH3U_JP
    const uint16_t id = static_cast<uint16_t>(w.entry[2] << 8 | w.entry[3]);
    if (gear3g_look_weapon(w.entry[0], id)) {  // (`entry` = one of its type to ask with; its id is put back)
        const uint16_t real_id = ppc::ld16(base, entry + 2);
        ppc::st16(base, entry + 2, id);
        const uint32_t m = weapon_model_of(ctx, base, entry);
        ppc::st16(base, entry + 2, real_id);
        return m;
    }
#else
    (void)ctx, (void)base, (void)entry;
#endif
    return w.model;
}

bool marked(uint8_t* base, uint32_t entry);
#if !MH3U_JP
// MH3G Weapon Looks was switched: a hunter with one of its weapons in hand, or as the look, loads the weapon again
void reload_switched(ppc::Context& ctx, uint8_t* base, uint32_t player) {
    static std::map<uint32_t, uint32_t> seen;  // hunter -> the switch count its weapon was loaded with (game thread)
    const uint32_t now = gear3g_looks_switched();
    const auto [it, fresh] = seen.try_emplace(player, now);
    if (fresh || it->second == now) return;
    const uint32_t pad = ppc::ld32(base, player + kPad);
    if (!pad) return;
    it->second = now;
    const uint32_t worn = pad + kWeaponWorn;
    const uint8_t type = ppc::ld8(base, worn);
    bool ours = gear3g_look_weapon(type, ppc::ld16(base, worn + 2)) ||
                (marked(base, worn) && gear3g_look_weapon(type, ppc::ld16(base, worn + kMark) & 0x7FFF));
    if (const std::optional<Look> l = player == local_player(base) ? look(base) : std::nullopt)
        if (const auto w = l->weapons.find(type); w != l->weapons.end())
            ours = ours || gear3g_look_weapon(type, static_cast<uint16_t>(w->second.entry[2] << 8 | w->second.entry[3]));
    if (ours) equip_weapon(ctx, base, player, worn);
}
#endif

void print_look(const std::string& name, const Look& l) {
    std::string weapons;
    for (const auto& [type, w] : l.weapons) weapons += " type " + std::to_string(type) + ":" + std::to_string(w.model);
    std::printf("transmog: %s's look = models %u %u %u %u %u%s%s\n", name.c_str(), l.model[0], l.model[1], l.model[2],
                l.model[3], l.model[4], weapons.empty() ? "" : ", weapons", weapons.c_str());
}

// while picking: the pieces whose equipped copy is no longer the one the pick began with (once changed, always)
uint32_t picked(uint8_t* base) {
    if (!g_pick.on || g_pick.pigment) return 0;
    const uint32_t ud = ppc::ld32(base, kSUserData);
    for (int s = 0; ud && s < kSlots; ++s)
        if (!(g_pick.touched & slot_bit(s)) &&
            std::memcmp(base + ud + kEquipped + 16 * s, g_pick.start[static_cast<size_t>(s)].data(), 16) != 0)
            g_pick.touched |= slot_bit(s);
    return g_pick.touched;
}

// The box's Equip screen (not a pick), game thread only: the slots whose equipped copy was changed there since it opened
struct EquipScreen {
    bool open = false;
    std::array<uint32_t, kSlots> start{};  // each copy's first word (type, level, id)
    uint32_t touched = 0;                  // slot_bit
};
EquipScreen g_equip;
uint32_t g_equip_ended = 0;  // the slots changed there once it has closed: armorUpdate puts them on again, as the look

bool in_town(uint8_t* base) {
    const uint32_t game = ppc::ld32(base, kSGame);
    return game && ppc::ld8(base, game + kScene) == 2;
}

void watch_equip_screen(uint8_t* base) {
    const uint32_t lobby = ppc::ld32(base, kSLobby), ud = ppc::ld32(base, kSUserData);
    const bool open = !g_pick.on && lobby && ud && in_town(base) && ppc::ld8(base, lobby + kMenu) == kEquipOpen;
    if (!open) {
        g_equip_ended |= g_equip.touched;
        g_equip = EquipScreen{};
        return;
    }
    for (int s = 0; s < kSlots; ++s) {
        const uint32_t now = ppc::ld32(base, ud + kEquipped + 16 * static_cast<uint32_t>(s));
        uint32_t& start = g_equip.start[static_cast<size_t>(s)];
        if (!g_equip.open) start = now;
        else if (now != start) g_equip.touched |= slot_bit(s);
    }
    g_equip.open = true;
}

// the hunter has a piece on (an entry of its pad) that isn't the one equipped in slot s: it is being tried on
bool tried_on(uint8_t* base, uint32_t entry, int s) {
    const uint32_t ud = ppc::ld32(base, kSUserData), copy = ud + kEquipped + 16 * static_cast<uint32_t>(s);
    return !g_pick.on && ud && in_town(base) && ppc::ld8(base, entry) != 0 &&
           (ppc::ld8(base, entry) != ppc::ld8(base, copy) || ppc::ld16(base, entry + 2) != ppc::ld16(base, copy + 2));
}

// the armor pieces (bits) the local hunter shows as they are, not as the look
uint32_t shown_as_is(uint8_t* base, uint32_t pad) {
    if (g_pick.on) return picked(base);
    watch_equip_screen(base);
    uint32_t bits = g_equip.touched;
    for (uint32_t p = 0; p < kPieces; ++p)
        if (tried_on(base, pad + kBlockB + 16 * p, static_cast<int>(p) + 1)) bits |= 1u << p;
    return bits;
}

// Two gear entries are the same piece: type, level, id and decorations alike (a talisman: its skills too). Left out:
// the bytes Transmog changes - an armor piece's dye (+4..+7: the look's colour, in block A and in the profile) and the
// mark (+0xE) - and a weapon's +4..+7 (unknown).
bool same_piece(const uint8_t* a, const uint8_t* b) {
    for (uint32_t i = 0; i < kMark; ++i)
        if ((a[0] == 6 || i < 4 || i >= 8) && a[i] != b[i]) return false;
    return true;
}

// the box index of a look piece: the entry as it was taken, else the same piece (re-dyed since), else the first of
// its type and id (decorations changed); -1 = no longer in the box
int box_index_of(uint8_t* base, uint32_t ud, const std::array<uint8_t, 16>& e) {
    int alike = -1, same = -1;
    for (int i = 0; i < kBoxSize; ++i) {
        const uint8_t* b = base + ud + kBox + 16 * static_cast<uint32_t>(i);
        if (std::memcmp(b, e.data(), 16) == 0) return i;
        if (same < 0 && same_piece(b, e.data())) same = i;
        if (alike < 0 && b[0] == e[0] && b[2] == e[2] && b[3] == e[3]) alike = i;
    }
    return same >= 0 ? same : alike;
}

// Transmog chosen: the real gear is noted, and the Equip screen opens in pick mode. pigment: Change Armor Pigment
// chosen, with a look - the editor opens on the look's pieces
bool start_pick(ppc::Context& ctx, uint8_t* base, uint32_t menu, bool pigment) {
    const uint32_t ud = ppc::ld32(base, kSUserData), player = local_player(base);
    const uint32_t pad = player ? ppc::ld32(base, player + kPad) : 0;
    if (!ud || !pad || (pigment && !look(base))) return false;
    g_pick = Pick{};
    g_pick.pigment = pigment;
    for (int s = 0; s < kSlots; ++s) {
        std::memcpy(g_pick.entry[static_cast<size_t>(s)].data(), base + ud + kEquipped + 16 * s, 16);
        g_pick.index[static_cast<size_t>(s)] = ppc::ld16(base, ud + kEquippedIndex + 2 * s);
    }
    if (!look(base)) {  // no look yet: the armor worn now
        Look l;
        for (uint32_t p = 0; p < kPieces; ++p) {
            l.entry[p] = g_pick.entry[p + 1];
            l.model[p] = model_of(ctx, base, pad, ud + kWorn + 16 * p);
        }
        std::lock_guard g(g_m);
        g_looks[hunter_name(base)] = l;
        save_file();
    }
    {
        std::lock_guard g(g_m);
        g_pick_real = g_pick.entry;
    }
    // the screen begins from the look: each look piece still in the box (a weapon: of the type worn) is its slot's
    // equipped copy and box index while picking; the hunter keeps the real gear on (no equip call), finish_pick puts
    // the copies back
    g_pick.start = g_pick.entry;
    if (const std::optional<Look> l = look(base)) {
        for (int s = pigment ? 1 : 0; s <= kPieces; ++s) {  // (the pigment editor: armor only)
            const std::array<uint8_t, 16>* lk = nullptr;
            if (s == 0) {
                const auto it = l->weapons.find(g_pick.entry[0][0]);
                if (it != l->weapons.end()) lk = &it->second.entry;
            } else {
                lk = &l->entry[static_cast<size_t>(s - 1)];
            }
            if (!lk || !(*lk)[0] || *lk == g_pick.entry[static_cast<size_t>(s)]) continue;
            const int i = box_index_of(base, ud, *lk);
            if (i < 0 || i == g_pick.index[static_cast<size_t>(s)]) continue;
            const uint32_t copy = ud + kEquipped + 16 * static_cast<uint32_t>(s);
            std::memcpy(base + copy, base + ud + kBox + 16 * static_cast<uint32_t>(i), 16);
            ppc::st16(base, ud + kEquippedIndex + 2 * static_cast<uint32_t>(s), static_cast<uint16_t>(i));
            std::memcpy(g_pick.start[static_cast<size_t>(s)].data(), base + copy, 16);
            g_pick.shown |= slot_bit(s);
        }
        for (uint32_t p = 0; pigment && p < kPieces; ++p)  // the look's pieces the editor colours: shown, or the real one
            if ((g_pick.shown & (1u << p)) || (l->entry[p][0] && same_piece(l->entry[p].data(), g_pick.entry[p + 1].data())))
                g_pick.edits |= 1u << p;
    }
    g_pick.on = true, g_pick.menu = menu, g_pick.player = player, g_pick.state = ppc::ld8(base, menu);
    if (g_debug)
        std::printf("transmog dbg: %s begins (menu %08X, player %08X), look shown in %02X, colours %02X\n",
                    pigment ? "pigment" : "pick", menu, player, g_pick.shown, g_pick.edits);
    return true;
}

// Back from Change Armor Pigment: the colours set there on the look's pieces become the look's, and the real gear's
// copies come back (block B's colour of a real piece the editor coloured: the real one again)
void finish_pigment(ppc::Context& ctx, uint8_t* base) {
    const uint32_t shown = g_pick.shown, edits = g_pick.edits;
    g_pick.on = false;
    {
        std::lock_guard g(g_m);
        g_pick_real.reset();
    }
    const uint32_t ud = ppc::ld32(base, kSUserData), player = local_player(base);
    const uint32_t pad = player ? ppc::ld32(base, player + kPad) : 0;
    if (g_debug) std::printf("transmog dbg: pigment ends (look shown in %02X, colours %02X)\n", shown, edits);
    if (!ud) return;
    if (std::optional<Look> l = look(base); l && edits) {
        bool changed = false;
        for (uint32_t p = 0; p < kPieces; ++p) {
            const uint8_t* colour = base + ud + kWorn + 16 * p + 4;
            if (!(edits & (1u << p)) || std::memcmp(l->entry[p].data() + 4, colour, 4) == 0) continue;
            std::memcpy(l->entry[p].data() + 4, colour, 4);
            changed = true;
        }
        if (changed) {
            const std::string name = hunter_name(base);
            {
                std::lock_guard g(g_m);
                g_looks[name] = *l;
                save_file();
            }
            print_look(name, *l);
        }
    }
    for (int s = 1; s <= kPieces; ++s) {
        if (!(shown & slot_bit(s))) continue;
        const uint32_t copy = ud + kEquipped + 16 * static_cast<uint32_t>(s);
        const std::array<uint8_t, 16>& real = g_pick.entry[static_cast<size_t>(s)];
        std::memcpy(base + copy, real.data(), 16);
        ppc::st16(base, ud + kEquippedIndex + 2 * static_cast<uint32_t>(s), g_pick.index[static_cast<size_t>(s)]);
        if (player != g_pick.player || !pad) continue;
        const uint32_t worn = pad + kBlockB + 16 * static_cast<uint32_t>(s - 1);
        if (same_piece(base + worn, real.data())) std::memcpy(base + worn + 4, real.data() + 4, 4);
        else equip(ctx, base, player, copy);
    }
}

void set_look_from_pick(ppc::Context& ctx, uint8_t* base, uint32_t ud, uint32_t pad, uint32_t changed);

// Back from the Equip screen: the armor equipped there becomes the look, a weapon of the real weapon's type becomes
// that type's weapon look, and all the real gear goes back on (a weapon of another type or a talisman changed there
// changes nothing)
void finish_pick(ppc::Context& ctx, uint8_t* base) {
    if (!g_pick.on) return;
    if (g_pick.pigment) return finish_pigment(ctx, base);
    const uint32_t changed = picked(base), shown = g_pick.shown;
    g_pick.on = false;  // from here the look shows again
    {
        std::lock_guard g(g_m);
        g_pick_real.reset();
    }
    const uint32_t ud = ppc::ld32(base, kSUserData), player = local_player(base);
    const uint32_t pad = player ? ppc::ld32(base, player + kPad) : 0;
    if (g_debug) std::printf("transmog dbg: pick ends, pieces changed %02X (look shown in %02X)\n", changed, shown);
    if (!ud) return;
    if (changed) set_look_from_pick(ctx, base, ud, pad, changed);
    for (int s = 0; s < kSlots; ++s) {  // the real gear back: what was changed, and the look pieces shown
        const uint32_t bit = slot_bit(s);
        if (!((changed | shown) & bit)) continue;
        const uint32_t copy = ud + kEquipped + 16 * s;
        const std::array<uint8_t, 16>& real = g_pick.entry[static_cast<size_t>(s)];
        std::memcpy(base + copy, real.data(), 16);
        ppc::st16(base, ud + kEquippedIndex + 2 * s, g_pick.index[static_cast<size_t>(s)]);
        if (player != g_pick.player || !pad) continue;
        // only shown: equipped again only if the hunter no longer wears the real piece (the screen never equipped it)
        const uint32_t worn = s == 0 ? pad + kWeaponWorn : pad + kBlockB + 16 * static_cast<uint32_t>(s - 1);
        if (!(changed & bit) && same_piece(base + worn, real.data())) continue;
        if (s == 0) equip_weapon(ctx, base, player, copy);
        else equip(ctx, base, player, copy);
    }
}

// the pieces changed while picking become the look (armor), and the weapon look of the real weapon's type
void set_look_from_pick(ppc::Context& ctx, uint8_t* base, uint32_t ud, uint32_t pad, uint32_t changed) {
    const std::string name = hunter_name(base);
    Look l = look(base).value_or(Look{});
    for (uint32_t p = 0; p < kPieces; ++p) {
        if (!(changed & (1u << p))) continue;
        std::memcpy(l.entry[p].data(), base + ud + kWorn + 16 * p, 16);
        if (pad) l.model[p] = model_of(ctx, base, pad, ud + kWorn + 16 * p);
    }
    if (changed & kWeaponBit) {
        const uint8_t real = g_pick.entry[0][0], now = ppc::ld8(base, ud + kEquipped);
        if (is_weapon(real) && now == real) {
            Weapon w;
            std::memcpy(w.entry.data(), base + ud + kEquipped, 16);
            w.model = weapon_model_of(ctx, base, ud + kEquipped);
            if (w.entry == g_pick.entry[0]) l.weapons.erase(real);  // the real weapon again: no look for the type
            else l.weapons[real] = w;
        } else if (g_debug) {
            std::printf("transmog dbg: weapon type %u picked for a type %u weapon: no weapon look\n", now, real);
        }
    }
    {
        std::lock_guard g(g_m);
        g_looks[name] = l;
        save_file();
    }
    print_look(name, l);
}

// the model of the look a marked armor entry carries (the entry briefly made the look's piece: type, id)
uint32_t marked_model(ppc::Context& ctx, uint8_t* base, uint32_t pad, uint32_t entry, uint8_t type) {
    const uint16_t id = ppc::ld16(base, entry + kMark) & 0x7FFF;
    uint8_t keep[4];
    std::memcpy(keep, base + entry, 4);
    ppc::st8(base, entry, id ? type : 0);
    ppc::st16(base, entry + 2, id);
    const uint32_t m = model_of(ctx, base, pad, entry);
    std::memcpy(base + entry, keep, 4);
    return m;
}
bool marked(uint8_t* base, uint32_t entry) { return (ppc::ld16(base, entry + kMark) & kMarked) != 0; }

// The gear of a list of entries (weapon, armor, talisman; any order) is the local hunter's own: its equipped weapon
// and armor copies (sUserData +0x60, the first 6) each match one of them. The game shows another hunter's gear in the
// local hunter's own block A (its status page, seen 2026-11-29: the page reads the local pad's block A and weapon, and
// holds the other hunter's gear there while it is open), so whose gear a block holds is told by what it holds, not
// where it is. The talisman is left out: the profile has none, so online the local hunter, rebuilt from its own
// profile, shows an empty talisman (type 6, id 0) while its equipped copy keeps the real one (seen 2026-12-07). Two
// hunters in the same weapon and armor with the same decorations would look alike - and get the local look.
bool own_gear(uint8_t* base, const uint32_t* entries, int n) {
    const uint32_t ud = ppc::ld32(base, kSUserData);
    if (!ud) return false;
    uint32_t used = 0;
    for (int s = 0; s < kSlots - 1; ++s) {  // weapon, chest .. head (not the talisman)
        // (while picking a look the copies hold look pieces: the real gear is the pick's)
        const uint8_t* mine = g_pick.on ? g_pick.entry[static_cast<size_t>(s)].data()
                                        : base + ud + kEquipped + 16 * static_cast<uint32_t>(s);
        int found = -1;
        for (int k = 0; k < n && found < 0; ++k)
            if (!(used & (1u << k)) && entries[k] >= 0x10000000 && entries[k] < 0x50000000 &&
                same_piece(base + entries[k], mine))
                found = k;
        if (found < 0) return false;
        used |= 1u << found;
    }
    return true;
}
// the local hunter's block A (+ weapon) holds its own gear (not another hunter's, shown on a status page)
bool block_a_own(uint8_t* base, uint32_t pad) {
    uint32_t e[kSlots] = {pad + kWeaponWorn};
    for (uint32_t p = 0; p < 6; ++p) e[p + 1] = pad + kBlockA + 16 * p;
    return own_gear(base, e, kSlots);
}

PPC_FUNC(set_part_model) {
    const uint32_t player = ctx.r[3], part = ctx.r[4], asked = ctx.r[5], lr = ctx.lr;
    debug_blocks(base, player, "setPartModel in", lr);
    if (part < kPieces && player && player != local_player(base)) {  // another hunter: the look its profile marks
        const uint32_t pad = ppc::ld32(base, player + kPad), e = pad + kBlockB + 16 * part;
        if (pad && marked(base, e) && ctx.r[5] == model_of(ctx, base, pad, e)) {
            ctx.r[5] = marked_model(ctx, base, pad, e, static_cast<uint8_t>(part + 1));
            if (g_debug) std::printf("transmog dbg: hunter %08X part %u model %u -> %u (marked)\n", player, part, asked, ctx.r[5]);
        }
    }
    if (part < kPieces && mod_enabled(Mod::Transmog) && player && player == local_player(base)) {
        const uint32_t pad = ppc::ld32(base, player + kPad);
        if (const std::optional<Look> l = look(base); l && pad && !(shown_as_is(base, pad) & (1u << part))) {
            if (ctx.r[5] == model_of(ctx, base, pad, pad + kBlockB + 16 * part)) ctx.r[5] = l->model[part];
        }
    }
    if (g_debug && player == local_player(base))
        std::printf("transmog dbg: setPartModel lr %08X part %u model %u -> %u force %u\n", lr, part, asked, ctx.r[5], ctx.r[6]);
    sub_028745C8__orig(ctx, base);
}

// FUN_021598C4(sPlayer, entry): a weapon entry's model number. Asked by the weapon model loader (FUN_028464B0, first
// call) for the local hunter's weapon: the weapon look's for its type, if there is one. The loader also loads the
// weapon's sound banks with that number (FUN_02846224 -> FUN_020DE418: sound\se\pl\wp\<class>\<number> and the
// class's com bank, bone or iron by the number), and the sound set-up in a quest (FUN_0209A1F4 from FUN_0215C0A0)
// asks here again for the number whose banks it attaches - it gets the same, or it finds no bank and the weapon makes
// no sound (charge, swings; user report 2026-12-09, seen in a trace: swo026 loaded, swo037 looked for). A class's
// per-model banks all have the same sound slots, so the look's sounds play in place of the real one's. Other askers
// keep the real number (some key behaviour on it, e.g. a per-model byte table at 0x102C23A0 read by 0x028E9140).
PPC_FUNC(weapon_model) {
    const uint32_t entry = ctx.r[4], lr = ctx.lr;
    sub_021598C4__orig(ctx, base);
    if (lr != kModelLookup && lr != kSoundLookup) return;
    const uint32_t player = local_player(base), pad = player ? ppc::ld32(base, player + kPad) : 0;
    const uint8_t type = ppc::ld8(base, entry);
    if (!pad || (entry != pad + kWeaponWorn && entry != pad + kWeaponNext)) {  // another hunter's: its marked look
        const uint16_t id = ppc::ld16(base, entry + kMark) & 0x7FFF;
        if (!marked(base, entry) || !id) return;
        const uint16_t real_id = ppc::ld16(base, entry + 2);
        ppc::st16(base, entry + 2, id);
        const uint32_t m = weapon_model_of(ctx, base, entry);
        ppc::st16(base, entry + 2, real_id);
        if (missing_model(type, m)) return;
        if (g_debug) std::printf("transmog dbg: hunter weapon type %u model %u -> %u (marked)\n", type, ctx.r[3], m);
        ctx.r[3] = m;
        return;
    }
    if (!mod_enabled(Mod::Transmog) || (shown_as_is(base, pad) & kWeaponBit) || tried_on(base, entry, 0)) return;
    const std::optional<Look> l = look(base);
    if (!l) return;
    const auto it = l->weapons.find(type);
    if (it == l->weapons.end()) return;
    const uint32_t m = look_model(ctx, base, entry, it->second);
    if (missing_model(type, m)) return;
    if (g_debug) std::printf("transmog dbg: weapon type %u model %u -> %u\n", type, ctx.r[3], m);
    ctx.r[3] = m;
}

// FUN_02198BEC(sUserData, hunter data, entry): may the hunter wear this armor piece. While picking a look (or colouring
// it) the weapon's class doesn't matter, only the gender: a piece has no model for the other one
PPC_FUNC(can_wear) {
    const uint32_t hunter = ctx.r[4], entry = ctx.r[5];
    sub_02198BEC__orig(ctx, base);
    if (ctx.r[3] || !g_pick.on) return;
    const uint8_t type = ppc::ld8(base, entry);
    if (type < 1 || type > kPieces) return;
    const ppc::Context saved = ctx;
    ctx.r[3] = ppc::ld32(base, kSPlayer), ctx.r[4] = entry;
    sub_02158D9C(ctx, base);  // its record
    const uint32_t record = ctx.r[3];
    ctx = saved;
    ctx.r[3] = record && (ppc::ld8(base, record + kWearers) & (ppc::ld8(base, hunter) ? kFemale : kMale)) ? 1 : 0;
}

void tick_names(uint8_t* base);

PPC_FUNC(armor_update) {
    const uint32_t player = ctx.r[3], lr = ctx.lr;
    debug_blocks(base, player, "armorUpdate in", lr);
    sub_02874398__orig(ctx, base);
    debug_blocks(base, player, "armorUpdate out", lr);
    if (!player) return;
#if !MH3U_JP
    reload_switched(ctx, base, player);
#endif
    if (player != local_player(base)) {  // another hunter: a part showing the real piece of a marked entry gets the look
        const uint32_t pad = ppc::ld32(base, player + kPad);
        if (!pad || (ppc::ld16(base, pad + kPending) & 0x1F)) return;
        for (uint32_t p = 0; p < kPieces; ++p) {
            const uint32_t e = pad + kBlockB + 16 * p;
            if (!marked(base, e)) continue;
            const uint32_t loaded = ppc::ld32(base, pad + kLoaded + 4 * p);
            const uint32_t want = marked_model(ctx, base, pad, e, static_cast<uint8_t>(p + 1));
            if (loaded != loads_as(want) && loaded == loads_as(model_of(ctx, base, pad, e))) ask_model(ctx, base, player, p, want);
        }
        return;
    }
    tick_names(base);
    if (g_pick.on) {
        const uint8_t state = ppc::ld8(base, g_pick.menu);
        if (g_debug && state != g_pick.state) std::printf("transmog dbg: box state %02X -> %02X\n", g_pick.state, state);
        g_pick.state = state;
        if (player != g_pick.player) finish_pick(ctx, base);  // the hunter was set up again (left the house)
    }
    const uint32_t pad = ppc::ld32(base, player + kPad);
    if (!pad) return;
    // models still loading: models are left for next time (in the Tavern the bits stay set - the pigment can't wait)
    const bool loading = (ppc::ld16(base, pad + kPending) & 0x1F) != 0;

    const std::optional<Look> l = look(base);
    if (!mod_enabled(Mod::Transmog)) {
        if (l && !loading) {  // switched off (here or in the title's Mods list): the real models back, the look forgotten
            for (uint32_t p = 0; p < kPieces; ++p)
                ask_model(ctx, base, player, p, model_of(ctx, base, pad, pad + kBlockB + 16 * p));
            forget(hunter_name(base));
            if (l->weapons.count(ppc::ld8(base, pad + kWeaponWorn)))  // the weapon loaded again, as itself
                equip_weapon(ctx, base, player, pad + kWeaponWorn);
        }
        return;
    }
    if (!l) {  // switched on, with no look for this hunter yet: what's worn now is the look
        if (!loading) take_look(ctx, base, pad);
        return;
    }
    const uint32_t own = shown_as_is(base, pad);
    // the Equip screen closed: what was put on there is put on again, now as the look (as a pick's end does: the bits of
    // models still loading can stay set for good, seen with a head piece this game has no model for)
    if (const uint32_t ended = std::exchange(g_equip_ended, 0); ended && !g_pick.on) {
        const uint32_t ud = ppc::ld32(base, kSUserData);
        for (int s = 1; ud && s <= kPieces; ++s)
            if (ended & slot_bit(s)) equip(ctx, base, player, ud + kEquipped + 16 * static_cast<uint32_t>(s));
        if (ud && (ended & kWeaponBit) && l->weapons.count(ppc::ld8(base, ud + kEquipped)))
            equip_weapon(ctx, base, player, ud + kEquipped);
    }
    const bool own_a = block_a_own(base, pad);  // not while block A holds another hunter's gear (a status page)
    for (uint32_t p = 0; p < kPieces; ++p) {
        const uint32_t loaded = ppc::ld32(base, pad + kLoaded + 4 * p);
        const uint32_t real = model_of(ctx, base, pad, pad + kBlockB + 16 * p);
        if (own & (1u << p)) {  // equipped while picking a look, or tried on: it shows as itself
            if (!loading && loaded != loads_as(real)) ask_model(ctx, base, player, p, real);
            continue;
        }
        if (!loading && loaded != loads_as(l->model[p]) && loaded == loads_as(real))
            ask_model(ctx, base, player, p, l->model[p]);
        // the look's pigment (block A +4..+7, the colour the model is drawn with)
        if (!own_a || (g_pick.on && (g_pick.edits & (1u << p)))) continue;  // (the pigment editor's colour meanwhile)
        const uint32_t colour = pad + kBlockA + 16 * p + 4;
        for (uint32_t b = 0; b < 4; ++b)
            if (ppc::ld8(base, colour + b) != l->entry[p][4 + b]) ppc::st8(base, colour + b, l->entry[p][4 + b]);
    }
}

// Online the profile carries the real gear (marked with the look), and the game builds your own hunter again from your
// own copy of it (FUN_0219A798, from the member table): real stats, and block A still your own gear (own_gear leaves
// the dye and the mark out).
PPC_FUNC(pack_profile) {
    const uint32_t out = ctx.r[4];
    if (g_debug) std::printf("transmog dbg: packProfile lr %08X out %08X\n", ctx.lr, out);
    sub_0219A99C__orig(ctx, base);
    if (!out || !mod_enabled(Mod::Transmog)) return;
    {
        std::lock_guard g(g_m);
        if (g_pick_real) {  // picking a look: the copies hold look pieces for the Equip screen, the real gear goes out
            std::memcpy(base + out + kProfileWeapon, (*g_pick_real)[0].data(), 16);
            for (int p = 0; p < kPieces; ++p)
                std::memcpy(base + out + kProfileOut[p], (*g_pick_real)[static_cast<size_t>(p + 1)].data(), 16);
        }
    }
    const std::optional<Look> l = look(base);
    if (!l) return;
    const auto id_of = [](const std::array<uint8_t, 16>& e) { return static_cast<uint16_t>(e[0] ? (e[2] << 8) | e[3] : 0); };
    for (int p = 0; p < kPieces; ++p) {  // the real piece goes out, marked with the look and in its colours
        const uint32_t e = out + kProfileOut[p];
        const std::array<uint8_t, 16>& lk = l->entry[static_cast<size_t>(p)];
        const bool same = ppc::ld8(base, e) == lk[0] && ppc::ld16(base, e + 2) == id_of(lk);
        if (same && std::memcmp(base + e + 4, lk.data() + 4, 4) == 0) continue;
        if (!same) ppc::st16(base, e + kMark, static_cast<uint16_t>(kMarked | id_of(lk)));
        std::memcpy(base + e + 4, lk.data() + 4, 4);
    }
    const uint32_t w = out + kProfileWeapon;
    const auto it = l->weapons.find(ppc::ld8(base, w));  // a weapon look for the type worn
    if (it != l->weapons.end() && !missing_model(it->first, it->second.model))
        ppc::st16(base, w + kMark, static_cast<uint16_t>(kMarked | id_of(it->second.entry)));
}

// Gear names on the status page (FUN_0215956C(sPlayer, type, id) -> the name, a tail call into the text lookup;
// asked every frame from 0x025E93E4 (FUN_025E9290, yours or another hunter's), r25 = the entry named - seen
// 2026-11-29 with MH3U_TRACE_TEXT): a piece with a look gets a name that switches every second between the real one
// and the look's, coloured (as GU shows layered armor). The game keeps the string it is given, so the strings are ours
// (a guest buffer per caller, group, name) and rewritten in place as they switch.
// The guild card (uIDLobbyGuildCardView, its gear names asked once from 0x026E9CE4) is left alone: it shows the real
// gear, and a transmog icon there read as a look it does not show (user, 2026-12-08).
constexpr uint32_t kNameEntryCaller = G(0x025E93E4);  // r25 = the entry
// text group of each equipment type (FUN_0215956C: u8 0x10021303[type] for 0-11, 0x100212EF[type] for 13-19)
constexpr uint8_t kGroupOf[20] = {0, 0x15, 0x16, 0x17, 0x18, 0x14, 0x19, 0x08, 0x09, 0x0A,
                                  0x0D, 0x0E, 0, 0x0F, 0x0B, 0x0C, 0x10, 0x12, 0x11, 0x13};
constexpr auto kFlip = std::chrono::milliseconds(1000);
constexpr const char* kLookColour = "<COL 7FD4FF>";
// the transmog icon (the Cha-Cha mask, as the lobby lists show Cha-Cha); MH3U_TRANSMOG_ICON=<x> another, =none none.
// Only icons the game's own text uses (C, K, and the numbered ones it fills in): unknown ones crashed the text drawing.
std::string g_icon = "<ICON C>";
// MH3U_TRANSMOG_ICON with commas (a test card): piece k (weapon, chest, arms, waist, legs, head) gets icons 4k..4k+3
std::vector<std::string> g_icon_card;
std::map<uint32_t, int> g_name_calls;  // debug: lookups per asker, printed every few seconds
std::string icon_for(uint8_t type) {
    if (g_icon_card.empty()) return g_icon;
    const size_t piece = type >= 7 ? 0 : type;  // weapon 0, chest 1 .. head 5
    std::string s;
    for (size_t k = 4 * piece; k < 4 * piece + 4 && k < g_icon_card.size(); ++k) s += "<ICON " + g_icon_card[k] + ">";
    return s;
}

struct Name {
    uint32_t guest = 0, cap = 0;
    std::string real, look;
    int shown = -1;  // 0 real, 1 look
};
std::map<std::tuple<uint32_t, uint32_t, uint32_t>, Name> g_names;  // (caller, group, id), game thread

bool guest_ok(uint32_t a) { return a >= 0x10000000 && a < 0x50000000; }

std::string guest_string(uint8_t* base, uint32_t a) {
    std::string s;
    for (; a && s.size() < 256; ++a) {
        const uint8_t c = ppc::ld8(base, a);
        if (!c) break;
        s += static_cast<char>(c);
    }
    return s;
}

// The gear the status page is naming, as the 7 entries of one hunter (any order) and the one being named:
// FUN_025E9290's r25 = the entry, r28 = the hunter's entry pointers (u32[7])
struct Named {
    std::array<uint32_t, 7> all{};
    uint32_t entry = 0;
};
Named named(ppc::Context& ctx, uint8_t* base, uint8_t type, uint16_t id) {
    Named n;
    // r28 = r1 + 0xC: the list FUN_025E9290 builds on its stack (pad +0x3B8 weapon, +0x338 head, +0x2F8 chest,
    // +0x308 arms, +0x318 waist, +0x328 legs, +0x348 talisman; pad = the shown player's) - the stack is not in
    // the heap's range guest_ok checks
    const uint32_t list = static_cast<uint32_t>(ctx.r[28]);
    for (uint32_t k = 0; k < 7 && list && list < 0xFFFFFF00u; ++k) n.all[k] = ppc::ld32(base, list + 4 * k);
    n.entry = static_cast<uint32_t>(ctx.r[25]);
    if (!guest_ok(n.entry) || ppc::ld8(base, n.entry) != type || ppc::ld16(base, n.entry + 2) != id) n.entry = 0;
    return n;
}

// the id of the look a named piece shows (0 = no piece), or -1: a marked entry (another hunter's) its mark; unmarked
// gear that is the local hunter's own (every entry of the list one of its equipped copies) its own look
int look_for(ppc::Context& ctx, uint8_t* base, uint32_t caller, uint8_t type, uint16_t id) {
    const Named n = named(ctx, base, type, id);
    if (g_debug) {  // seat / local hunter / the block named, as they change
        static uint64_t last = 0;
        const uint32_t game = ppc::ld32(base, kSGame), local = local_player(base), sp = ppc::ld32(base, kSPlayer);
        const uint8_t seat = game ? base[game + kSeat] : 0xFF;
        const uint64_t now = (static_cast<uint64_t>(seat) << 56) ^ (static_cast<uint64_t>(local) << 24) ^ (n.entry & ~0xFFFu);
        if (now != last) {
            last = now;
            std::printf("transmog dbg: status page: seat %u local %08X entry %08X | players", seat, local, n.entry);
            for (uint32_t i = 0; sp && i < 4; ++i)
                if (const uint32_t p = ppc::ld32(base, sp + 0x40 + 4 * i); guest_ok(p)) std::printf(" %08X(pad %08X)", p, ppc::ld32(base, p + kPad));
            std::printf("\n");
        }
    }
    if (g_debug && n.entry) {  // where each screen's entries live (once per asker and entry)
        static std::set<std::pair<uint32_t, uint32_t>> seen;
        if (seen.emplace(caller, n.entry).second) {
            const uint32_t sp = ppc::ld32(base, kSPlayer), local = local_player(base);
            std::printf("transmog dbg: entries from %08X: entry %08X list", caller, n.entry);
            for (uint32_t e : n.all) std::printf(" %08X", e);
            std::printf(" | sUserData %08X local %08X pad %08X |", ppc::ld32(base, kSUserData), local,
                        local ? ppc::ld32(base, local + kPad) : 0);
            for (uint32_t i = 0; sp && i < 4; ++i)
                if (const uint32_t p = ppc::ld32(base, sp + 0x40 + 4 * i); guest_ok(p))
                    std::printf(" seat%u %08X pad %08X", i, p, ppc::ld32(base, p + kPad));
            std::printf("\n");
        }
    }
    if (!n.entry) return -1;
    // the local hunter's own gear shows its look as it is now (the status page, yours or another hunter's, reads the
    // local pad's block A / weapon either way: told by what the page holds). Another hunter's gear shows the look its
    // mark names.
    const uint32_t ud = ppc::ld32(base, kSUserData);
    const bool own = ud && mod_enabled(Mod::Transmog) && own_gear(base, n.all.data(), 7);
    if (g_debug) {  // the page's gear against the hunter's own, as the verdict changes
        static int last = -1;
        if (static_cast<int>(own) != last) {
            last = own;
            std::printf("transmog dbg: status page holds %s gear:", own ? "its own" : "another hunter's");
            for (uint32_t e : n.all)
                if (guest_ok(e)) std::printf(" %02X:%u%s", ppc::ld8(base, e), ppc::ld16(base, e + 2), marked(base, e) ? "*" : "");
            std::printf(" | own");
            for (uint32_t s = 0; ud && s < kSlots; ++s)
                std::printf(" %02X:%u", ppc::ld8(base, ud + kEquipped + 16 * s), ppc::ld16(base, ud + kEquipped + 16 * s + 2));
            std::printf("\n");
        }
    }
    if (!own) return marked(base, n.entry) ? ppc::ld16(base, n.entry + kMark) & 0x7FFF : -1;
    const std::optional<Look> l = look(base);
    if (!l) return -1;
    const auto id_of = [](const std::array<uint8_t, 16>& e) { return e[0] ? (e[2] << 8) | e[3] : 0; };
    if (type >= 1 && type <= 5) {
        const std::array<uint8_t, 16>& lk = l->entry[type - 1u];
        return lk[0] != type || id_of(lk) != id ? id_of(lk) : -1;
    }
    const auto it = l->weapons.find(type);
    return it != l->weapons.end() && ppc::ld8(base, ud + kEquipped) == type ? id_of(it->second.entry) : -1;
}

void write_name(uint8_t* base, Name& n, int which) {
    if (n.shown == which || !n.guest) return;
    const std::string& s = which ? n.look : n.real;
    std::memcpy(base + n.guest, s.c_str(), s.size() + 1);
    n.shown = which;
}

int flip_now() {
    return static_cast<int>(std::chrono::steady_clock::now().time_since_epoch() / kFlip % 2);
}

uint32_t name_hook(ppc::Context& ctx, uint8_t* base, uint32_t self, uint32_t group, uint32_t index, uint32_t caller,
                   uint32_t text) {
    if (caller != kNameEntryCaller) return 0;
    if (g_debug) ++g_name_calls[caller];
    uint8_t type = 0;
    for (uint8_t t = 1; t < 20 && !type; ++t)
        if (kGroupOf[t] == group && t != 6) type = t;
    if (!type || !text) return 0;
    const int look_id = look_for(ctx, base, caller, type, static_cast<uint16_t>(index));
    if (look_id < 0) return 0;
    std::string look_name = "------";
    if (look_id) {
        const ppc::Context saved = ctx;
        ctx.r[3] = self, ctx.r[4] = group, ctx.r[5] = static_cast<uint32_t>(look_id);
        sub_02141DE0__orig(ctx, base);
        if (const uint32_t ours = replaced_text(base, group, static_cast<uint32_t>(look_id))) ctx.r[3] = ours;
        look_name = guest_string(base, ctx.r[3]);
        ctx = saved;
    }
    Name& n = g_names[{caller, group, index}];
    std::string real = guest_string(base, text);
    std::string look_text = icon_for(type) + kLookColour + look_name + "</COL>";
    if (g_debug && (real != n.real || look_text != n.look))
        std::printf("transmog dbg: name from %08X: %s / %s\n", caller, real.c_str(), look_text.c_str());
    if (real != n.real || look_text != n.look) n.shown = -1;
    n.real = std::move(real), n.look = std::move(look_text);
    const uint32_t need = static_cast<uint32_t>(std::max(n.real.size(), n.look.size()) + 1);
    if (need > n.cap)
        if (core::GuestMemory* gm = core::GuestMemory::current()) {
            n.cap = std::max<uint32_t>(need, 96);
            n.guest = gm->alloc_hle(n.cap, 4);
            n.shown = -1;
        }
    write_name(base, n, flip_now());
    return n.guest;
}

// the names handed out switch as time passes (rewritten in place; labels drawn from them follow)
void tick_names(uint8_t* base) {
    if (g_debug) {
        static auto last = std::chrono::steady_clock::now();
        if (const auto now = std::chrono::steady_clock::now(); now - last > std::chrono::seconds(3)) {
            for (const auto& [caller, n] : g_name_calls) std::printf("transmog dbg: names asked from %08X: %d in 3 s\n", caller, n);
            g_name_calls.clear();
            last = now;
        }
    }
    if (g_names.empty()) return;
    const int which = flip_now();
    for (auto& [key, n] : g_names) write_name(base, n, which);
}

}  // namespace

void transmog_box_before(ppc::Context& ctx, uint8_t* base, uint32_t lobby) {
    const uint32_t menu = lobby + kMenu;
    if (g_pick.on) {  // the menu again: back from the Equip screen (the cursor back on Transmog) or the pigment editor
        const bool pick = !g_pick.pigment;
        finish_pick(ctx, base);
        if (pick && ppc::ld16(base, menu + 6) == kManage) ppc::st16(base, menu + 8, kEntry);
    }
    const bool on = mod_enabled(Mod::Transmog);
    const uint16_t entries = on ? kManageEntries + 1 : kManageEntries;
    if (ppc::ld16(base, kCounts + 2 * kManage) != entries) ppc::st16(base, kCounts + 2 * kManage, entries);
    const uint16_t option = ppc::ld16(base, menu + 6);
    if (option == kManage && ppc::ld16(base, menu + 0xA) == 1 && ppc::ld16(base, menu + 0xE) != entries) {
        ppc::st16(base, menu + 0xE, entries);  // switched while its entries are open
        if (ppc::ld16(base, menu + 8) >= entries) ppc::st16(base, menu + 8, entries - 1);
    }
    const bool ours = on && option == kManage;
    if (ours != g_texts_ours) {
        g_texts_ours = ours;
        if (ours) {
            set_text(0x2E, kLabel, "Transmog", kLabelCaller);
            set_text(0x2F, kHelpText, "Equip armor, or a weapon of your type, for\r\nits look only. Your real gear comes back.",
                     kHelpCaller);
        } else {  // the game's own texts again (in the game's language)
            clear_text(0x2E, kLabel, kLabelCaller);
            clear_text(0x2F, kHelpText, kHelpCaller);
        }
    }
}

void transmog_box_after(ppc::Context& ctx, uint8_t* base, uint32_t lobby) {
    const uint32_t menu = lobby + kMenu;
    if (ctx.r[3] != 1 || !mod_enabled(Mod::Transmog)) return;
    const uint16_t option = ppc::ld16(base, menu + 6), entry = ppc::ld16(base, menu + 8);
    if (option == kAppearance && entry == kPigment) {  // the editor opens as it is, on the look's pieces
        start_pick(ctx, base, menu, true);
        return;
    }
    if (option != kManage || entry != kEntry) return;
    // the state machine reads the entry after the step: Equip (entry 0), in pick mode
    if (start_pick(ctx, base, menu, false)) ppc::st16(base, menu + 8, 0);
}

namespace {
// the item box menu's step (FUN_021F0E7C, lobby r3; 1 when an entry is chosen)
PPC_FUNC(box_step) {
    const uint32_t lobby = ctx.r[3];
    transmog_box_before(ctx, base, lobby);
    sub_021F0E7C__orig(ctx, base);
    transmog_box_after(ctx, base, lobby);
}
}  // namespace

void register_transmog(const std::filesystem::path& file) {
    g_file = file;
    if (char* v = nullptr; _dupenv_s(&v, nullptr, "MH3U_TRANSMOG_DEBUG") == 0 && v) {
        g_debug = true;
        std::free(v);
    }
    if (char* v = nullptr; _dupenv_s(&v, nullptr, "MH3U_TRANSMOG_ICON") == 0 && v) {
        const std::string s = v;
        std::free(v);
        if (s.find(',') == std::string::npos) {
            g_icon = s == "none" ? std::string() : "<ICON " + s + ">";
        } else {
            std::stringstream ss(s);
            for (std::string t; std::getline(ss, t, ',');) g_icon_card.push_back(t);
        }
    }
    load_file();
    set_text_hook(&name_hook);
    ppc::set_override(G(0x028745C8), &set_part_model);
    ppc::set_override(G(0x02874398), &armor_update);
    ppc::set_override(G(0x0219A99C), &pack_profile);
    ppc::set_override(G(0x021598C4), &weapon_model);
    ppc::set_override(G(0x02198BEC), &can_wear);
    ppc::set_override(G(0x021F0E7C), &box_step);
}

}  // namespace mh3u::game
