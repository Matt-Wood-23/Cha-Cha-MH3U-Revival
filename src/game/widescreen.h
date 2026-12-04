// Ultrawide (Aspect Ratio in CFG > Display Settings): the game drawn wider than 16:9, the HUD at the screen edges and
// menus 16:9 in the middle (widescreen.cpp). The render targets are the renderer's (gfx::set_widescreen).
#pragma once

#include <string>

namespace mh3u::game {

void register_widescreen();
// How much wider than 16:9 the picture is (1 = 16:9, 1.333 = 2560x1080, 2 = 32:9). Set once, before the game runs:
// the HUD's layouts take their width when they are made.
void set_widescreen(float factor);
float widescreen();
// The factor for the Aspect Ratio setting (config.ini aspect_ratio: "16:9", "auto", "21:9", "32:9") and the screen
// the picture fills (pixels): auto follows its shape (16:9 and narrower: 1).
float aspect_factor(const std::string& setting, int width, int height);

}  // namespace mh3u::game
