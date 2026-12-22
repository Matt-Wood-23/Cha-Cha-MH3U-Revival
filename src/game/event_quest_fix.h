// Event quests hosted by a Japanese player, readable on this (US) game (event_quest_fix.cpp).
#pragma once

#include <cstdint>
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace mh3u::game {

// The game's own files (the guest file system), read the first time a JP quest needs its Western names.
struct EventQuestFiles {
    std::function<std::vector<std::string>(const std::string& dir)> list;  // file names in a guest directory
    std::function<std::vector<uint8_t>(const std::string& path)> read;     // a whole file, empty if missing
};

void register_event_quest_fix(EventQuestFiles files);

// Our English for a Japanese event quest whose Western copy is a DUMMY placeholder (US / EU build): name, objective,
// sub objective, failure, client, description; null for any other number.
using QuestText = std::array<const char*, 6>;
#if !MH3U_JP
const QuestText* jp_quest_text(uint32_t quest);
#endif

}  // namespace mh3u::game
