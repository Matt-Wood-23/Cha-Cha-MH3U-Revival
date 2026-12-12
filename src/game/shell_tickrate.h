// Multi-hit bowgun shots and Bow arrows on the console's 30 Hz tick, so they hit the same at any frame rate
// (shell_tickrate.cpp).
#pragma once

namespace mh3u::game {

void register_shell_tickrate();

}  // namespace mh3u::game
