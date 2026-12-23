// MH3G Exclusive Gear (a mod, mods.h; US / EU game only): the gear the Western game hides (gear3g.cpp), and MH3G Weapon
// Looks (a mod of its own): the Japanese looks and names of the 19 weapons the West gave others.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace mh3u::core {
class GuestMemory;
}

namespace mh3u::game {

#if !MH3U_JP
// The folder with the collab weapons' five model files (laid out like the game's content folder) under <data>/mods:
// MH3U_ExclusiveGear/content, or mods/content itself; empty while any is missing (the weapons stay hidden then).
std::filesystem::path find_gear3g_weapons(const std::filesystem::path& mods_dir);
// The same for the 16 model files of MH3G Weapon Looks, in the same places (they come in the same download).
std::filesystem::path find_gear3g_looks(const std::filesystem::path& mods_dir);
void register_gear3g(core::GuestMemory& mem, bool weapon_files);  // after mods.ini is read
bool gear3g_weapons();                         // the weapons are unlocked (the mod is on and has their files)
void set_gear3g_active(bool on);               // the mod's switch
void set_gear3g_looks_active(bool on);         // MH3G Weapon Looks' switch
bool gear3g_look_weapon(uint8_t type, uint16_t id);  // a weapon whose model that switch changes (type = equipment type)
uint32_t gear3g_looks_switched();              // goes up with every switch: hunters holding such a weapon load it again

struct Gear3gQuest {
    uint32_t id = 0;
    std::vector<uint8_t> data;  // a Western quest record (q_<id>.quest)
};
// The quests that reward the gear's tickets, made from the player's own game files: read = a whole guest file
// (/vol/content/...), empty if missing.
std::vector<Gear3gQuest> gear3g_quests(const std::function<std::vector<uint8_t>(const std::string& path)>& read);
#endif

}  // namespace mh3u::game
