// Transmog (a mod, mods.h): keep the look of one armor set while wearing another (transmog.cpp).
#pragma once

#include <cstdint>
#include <filesystem>

namespace mh3u::ppc {
struct Context;
}

namespace mh3u::game {

// file: where the looks are kept (one per hunter name), beside the game's save.
void register_transmog(const std::filesystem::path& file);

// The item box menu's Manage Equipment > Transmog, from item_sets.cpp's hook on the menu's step (FUN_021F0E7C,
// lobby = its r3): before = ahead of the step, after = once it has run (r3 = its result).
void transmog_box_before(ppc::Context& ctx, uint8_t* base, uint32_t lobby);
void transmog_box_after(ppc::Context& ctx, uint8_t* base, uint32_t lobby);

}  // namespace mh3u::game
