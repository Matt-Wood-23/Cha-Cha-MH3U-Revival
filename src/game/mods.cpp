#include "mods.h"

#include "game_addr.h"

#include <atomic>
#include <cstdio>

namespace mh3u::game {
namespace {

constexpr int kCount = static_cast<int>(Mod::Count);

const ModInfo kInfo[kCount] = {
    {"quest_scaling", "Quest Scaling",
     {"Monster HP follows the number", "of hunters on a Port Tanzia quest."},
     "Large monsters on Port Tanzia\nquests get the health for the\nhunters on the quest, as in\nlater games: 65% alone, 80% for\ntwo, 90% for three, full health\nfor four.", true, true},
    {"auto_carve", "Auto Carve",
     {"Hold the button to keep carving,", "gathering and mining."},
     "Hold the gather button on a\ncarcass, a gathering spot or a\nmining point: it keeps going\nuntil you let go or the spot is\nused up.", true, true},
    {"texture_packs", "Texture Packs",
     {"Replacement textures from the", "texture_replacements folder."},
     "Textures in the\ntexture_replacements folder (in\nCha-Cha's data folder) are used\nin place of the game's own. Turn\nit off to see the original ones.", true, true},
    {"instant_gathering", "Instant Gathering",
     {"One gather, mine or net swing", "takes all a spot has to offer."},
     "One gathering, mining or bug net\nanimation collects everything\nthe spot has left. Each item\nstill rolls its reward and the\ntool's breakage as usual; a\nbroken tool stops it there.\nCarving is Instant Carve.", false, true},
    {"instant_carve", "Instant Carve",
     {"One carve takes every carve", "a monster has left."},
     "One carving motion takes all\nthe carves left on a monster,\non land and under water. Each\ncarve still rolls its own\nreward, as usual.", false, true},
    {"auto_delivery", "Auto Delivery",
     {"Delivery goals are handed in as", "soon as your pouch holds enough."},
     "On gathering quests the items\nasked for are delivered on the\nspot as soon as your pouch holds\nenough of them - no trip to the\ndelivery box. Items you carry in\nyour arms, like eggs, still go\nto camp as usual.", false, true},
    {"key_quest_markers", "Key Quest Markers",
     {"A star on key and urgent quests,", "coloured by what you still need."},
     "In the village and Port Tanzia\nquest lists, key quests get a\ngold star and urgent quests a\nred one while you still need\nthem to progress; cleared ones\nturn grey. Quests that are one\nchoice of several get no star.", false, true},
    {"loclac", "Loc Lac City",
     {"Replaces Port Tanzia with Loc", "Lac City from Monster Hunter Tri."},
     "Replaces Port Tanzia with Loc\nLac City from Monster Hunter\nTri, from the next time you\nenter it. Time of day and\nsandstorm: CFG tab, Mods. Its\nfiles: the Loc Lac City zip,\nextracted into the mods folder.", false, false,
     {"Not installed: its files are", "missing (see the details)."},
     "Loc Lac City's files are not\ninstalled. Extract the Loc Lac\nCity zip (its GitHub release)\ninto the mods folder in\nCha-Cha's data folder, where\nmods.ini is, then restart\nCha-Cha."},
    {"transmog", "Transmog",
     {"Wear the look of other gear", "with the stats of your own."},
     "Switch it on, then at the item\nbox choose Manage Equipment,\nTransmog: armor (or a weapon\nof your weapon's type) equipped\nthere becomes your look, and\nyour real gear goes back on.\nOthers online see the look too.", false, true},
#if !MH3U_JP
    {"exclusive_gear", "MH3G Exclusive Gear",
     {"Armor and weapons of the Japanese", "game at the Smithy."},
     "Brings back the gear that only\nthe Japanese game let you\nforge. Each set needs a ticket:\nwith this on, DLC > Official\nlists the quests that give them.\nOthers online see plain gear\nunless they have this mod too.", true, true,
     {"Armor only. The weapons are an", "optional extra: DLC > Mods."},
     "Adds the armor only the\nJapanese game let you forge.\nDLC > Official has its ticket\nquests. The weapons are a\nseparate download: extract that\nzip into the data/mods folder,\nthen restart Cha-Cha.",
     "Exclusive Gear"},
    {"weapon_looks", "MH3G Weapon Looks",
     {"Japanese looks and names for", "weapons the West changed."},
     "The West gave 19 weapons other\nlooks and names. This brings the\nJapanese ones back: Tenebra is\nTessaiga, Bushido the Ultrahard\nBlades. Only you see it, and\nothers with it on.", false, true,
     {"Not installed: its files are", "missing (see the details)."},
     "The Japanese weapon models are\nnot installed. Extract the MH3G\nExclusive Gear weapons zip (its\nGitHub release) into the\ndata/mods folder, then restart\nCha-Cha."},
#endif
};

std::atomic<bool> g_on[kCount] = {kInfo[0].default_on, kInfo[1].default_on, kInfo[2].default_on, kInfo[3].default_on,
                                  kInfo[4].default_on, kInfo[5].default_on, kInfo[6].default_on, kInfo[7].default_on,
                                  kInfo[8].default_on,
#if !MH3U_JP
                                  kInfo[9].default_on, kInfo[10].default_on,
#endif
};
static_assert(kCount == (kJpGame ? 9 : 11), "g_on: one default per mod");
std::atomic<bool> g_missing[kCount] = {};
std::atomic<bool> g_partly[kCount] = {};
std::function<void(Mod, bool)> g_listener;

}  // namespace

const ModInfo& mod_info(Mod m) { return kInfo[static_cast<int>(m)]; }
bool mod_enabled(Mod m) { return g_on[static_cast<int>(m)].load(std::memory_order_relaxed); }
bool mod_files_missing(Mod m) { return g_missing[static_cast<int>(m)].load(std::memory_order_relaxed); }
void set_mod_partly_missing(Mod m, bool missing) { g_partly[static_cast<int>(m)].store(missing, std::memory_order_relaxed); }
bool mod_shows_missing(Mod m) {
    return mod_info(m).missing_summary && (mod_files_missing(m) || g_partly[static_cast<int>(m)].load(std::memory_order_relaxed));
}
void set_mod_files_missing(Mod m, bool missing) {
    g_missing[static_cast<int>(m)].store(missing, std::memory_order_relaxed);
    if (missing && mod_enabled(m)) set_mod_enabled(m, false);
}
void set_mod_enabled(Mod m, bool on) {
    if (on && mod_files_missing(m)) {
        std::printf("mods: %s stays off: its files are missing\n", kInfo[static_cast<int>(m)].key);
        on = false;
    }
    g_on[static_cast<int>(m)].store(on, std::memory_order_relaxed);
    if (g_listener) g_listener(m, on);
}
void set_mod_listener(std::function<void(Mod, bool)> listener) { g_listener = std::move(listener); }

}  // namespace mh3u::game
