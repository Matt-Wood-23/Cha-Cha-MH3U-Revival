// Game text lookups (text_trace.cpp): MH3U_TRACE_TEXT logs which code asks for which text; set_text replaces entries.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace mh3u::ppc {
struct Context;
}

namespace mh3u::game {

void register_text_trace();
// The game gets this text for (group, index) from now on - asked from `caller` only (the return address of the lookup),
// or from anywhere with caller 0; any thread, may be changed again (the copy the game was given changes with it, so
// a label already made from it shows the new text where the object redraws from its string). Groups: 0x04 item names (index = item id),
// 0x2E GUI\font\lobby\Shop, 0x2F lobby\Help, 0x35 lobby\NpcName (docs/research-log.md, "Game text lookups").
void set_text(uint32_t group, uint32_t index, const std::string& utf8, uint32_t caller = 0);
// The guest copy of that replacement the game was last given (0 before its first lookup): text objects made from it
// point at it.
uint32_t text_guest(uint32_t group, uint32_t index, uint32_t caller = 0);
// The game's own text for (group, index, caller) again (a set_text undone).
void clear_text(uint32_t group, uint32_t index, uint32_t caller = 0);
// One hook on every lookup, on the game's thread: the guest string the game gets instead, or 0 for the usual one
// (`text`). self = the sID asked (to look up other text: sub_02141DE0__orig(self, group, index)); ctx holds the
// lookup's registers after it, so the asker's non-volatile ones (r14-r31) are still its own.
// (`text` is the replacement when set_text has one for the lookup)
using TextHook = std::function<uint32_t(ppc::Context& ctx, uint8_t* base, uint32_t self, uint32_t group, uint32_t index,
                                        uint32_t caller, uint32_t text)>;
void set_text_hook(TextHook hook);
// The guest copy of set_text's text for (group, index), 0 if there is none: for a hook that looks up another text.
uint32_t replaced_text(uint8_t* base, uint32_t group, uint32_t index);

}  // namespace mh3u::game
