// Live control for automated tests (MH3U_CONTROL=<file>): a test appends commands to the file while the game runs and
// reads game state from outside through <file>.status (test_control.cpp).
#pragma once

#include "host_input.h"

#include <cstdint>

namespace mh3u::os {

// Reads MH3U_CONTROL; nothing happens without it.
void test_control_init();
// From the game's pad reads (input.cpp, after the input script): picks up new commands, adds the live presses to `s`
// and now and then rewrites the status file. `frame` is the input script's clock.
void test_control_apply(input::PadState& s, uint32_t frame);
// The frame dump the "shot" command asks for (gfx::dump_next_frame; set by main, os does not link gfx).
void set_test_shot_hook(void (*dump_next_frame)());

}  // namespace mh3u::os
