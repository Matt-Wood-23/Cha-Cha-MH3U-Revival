// Ultrawide (Aspect Ratio in CFG > Display Settings): the game drawn wider than 16:9, the HUD at the screen edges and
// menus 16:9 in the middle (widescreen.cpp). The render targets are the renderer's (gfx::set_widescreen).
#pragma once

#include <string>

namespace mh3u::game {

void register_widescreen();
// The widest picture supported: 3440x1440 (43:18). 21:9 is the widest tested; 32:9 was dropped (user 2026-12-06).
constexpr float kMaxWide = (43.0f / 18.0f) / (16.0f / 9.0f);
// How much wider than 16:9 the picture is (1 = 16:9, 1.333 = 2560x1080, at most kMaxWide). Set once, before the game
// runs: the HUD's layouts take their width when they are made.
void set_widescreen(float factor);
float widescreen();
// The factor for the Aspect Ratio setting (config.ini aspect_ratio: "16:9", "auto", "21:9") and the screen the picture
// fills (pixels): auto follows its shape (16:9 and narrower: 1; wider than kMaxWide: kMaxWide, bars at the sides).
float aspect_factor(const std::string& setting, int width, int height);
// Cha-Cha's own overlays (the on-screen keyboard) draw their pieces through the layout of the screen under them: while
// on, those pieces are centred on the screen whatever that layout's place (the chat window's is at the left edge) and
// skip its regions (the chat's right half goes to the right edge); a full-screen piece covers the whole screen.
void set_overlay(bool on);

}  // namespace mh3u::game
