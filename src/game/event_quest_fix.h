// Event quests hosted by a Japanese player, readable on this (US) game (event_quest_fix.cpp).
#pragma once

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

}  // namespace mh3u::game
