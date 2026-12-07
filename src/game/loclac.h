// Loc Lac City mod runtime: binds the compiled Cemu patch set ("loclac"), its mods.ini presets
// (loclac_night_mode, loclac_sandstorm), and its boot-ctor facility/NPC table switcher.
#pragma once

#include <filesystem>

#include "guest_memory.h"

namespace mh3u::game {

// Where Loc Lac's content (the release zip's MH3U_LocLac/content: stage, music and text files) is, under
// <data>/mods: loclac/content, loclac/MH3U_LocLac/content (the zip extracted into mods/loclac) or MH3U_LocLac/content
// (the zip extracted into mods) - the first with every file. Empty when none has them all (logged).
std::filesystem::path find_loclac_content(const std::filesystem::path& mods_dir);

// Preset values stored in <data>/mods/mods.ini (defaults 0, 0).
// night_mode: 0 hourly, 1 half-hourly, 2 always day, 3 always night.
// sandstorm:  0 off, 1 on.
int loclac_night_mode();
void set_loclac_night_mode(int mode);
int loclac_sandstorm();
void set_loclac_sandstorm(int on);

// Commits the Loc Lac codecave, registers the facility boot-ctor hook (derived from the patch set),
// pushes presets, and activates the patch set if Mod::LocLac is enabled at boot.
void register_loclac(core::GuestMemory& mem);

// Activates or deactivates Loc Lac's code/data patches at the title screen (called from mod listener).
void set_loclac_active(bool on);

}  // namespace mh3u::game
