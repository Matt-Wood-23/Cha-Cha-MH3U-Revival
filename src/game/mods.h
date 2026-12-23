// Cha-Cha's mods, switched on and off in the main menu's DLC > Mods (dlc_menu.cpp; user decision 2026-11-05) and in
// the field menu's CFG tab > Mods (field_gfx.cpp; user 2026-11-09, with Texture Packs moved here from Display
// Settings). Both lists are built from this table; mods with in_game == false (such as Loc Lac, which replaces town
// files and patches before Port Tanzia loads) appear in the main menu's DLC > Mods only. The features ask
// mod_enabled() each time they act; boot code loads and saves the switches (<data>/mods/mods.ini). Item sets are not
// a mod (and are off).
#pragma once

#include <functional>

namespace mh3u::game {

enum class Mod { QuestScaling, AutoCarve, TexturePacks, InstantGathering, InstantCarve, AutoDelivery, KeyQuestMarkers, LocLac,
                 Transmog,
#if !MH3U_JP
                 ExclusiveGear,  // US / EU game only (gear3g.cpp): the Japanese game has this armor
                 WeaponLooks,    // the same: the Japanese looks of weapons the West changed
#endif
                 Count };

struct ModInfo {
    const char* key;      // mods.ini key
    const char* name;     // list row and title
    const char* goal[2];  // what it does, two short lines
    const char* summary;  // longer text ('\n' between lines, up to 7 of at most ~32 characters: the DLC
                          // detail box overflows at ~38)
    bool default_on;      // until mods.ini says otherwise
    bool in_game;         // shown in the field menu's CFG > Mods (false = title-screen DLC > Mods only)
    // for a mod with files of its own (Loc Lac; Weapon Looks; Exclusive Gear's weapons): goal / summary while they are missing (else null)
    const char* missing_goal[2];
    const char* missing_summary;
    const char* short_name;  // CFG > Mods row when name is too wide for it (over ~17 characters), else null
};

const ModInfo& mod_info(Mod m);
bool mod_enabled(Mod m);  // any thread
void set_mod_enabled(Mod m, bool on);
// A mod whose files are missing (boot code checks; Loc Lac without its content) stays off: set_mod_enabled(m, true)
// is refused, so mods.ini's switch and a ticked DLC row change nothing, and the DLC list shows missing_goal /
// missing_summary. Set before the switches are loaded.
void set_mod_files_missing(Mod m, bool missing);
bool mod_files_missing(Mod m);
// A mod that works without its files, only with less (Exclusive Gear: armor, no weapons): it can still be switched on,
// but its rows show missing_goal / missing_summary too.
void set_mod_partly_missing(Mod m, bool missing);
bool mod_shows_missing(Mod m);  // either kind: show missing_goal / missing_summary
// Told of every switch (from set_mod_enabled, any thread): mods that act from outside the game code (Texture Packs).
void set_mod_listener(std::function<void(Mod, bool)> listener);

}  // namespace mh3u::game
