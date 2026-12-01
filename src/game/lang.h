// Cha-Cha's own in-game texts in the game's language. The source texts are English (as written in the code);
// set_language("ja") - the JP build - looks each one up in lang_ja.inc, a table generated from the translation sheet
// (the workspace's scripts/chacha_jp/lang_sheet.py). A text without a translation stays English.
//
// The texts reach the game through two places, which translate them: gui::guest_string (settings pages, the CFG tab,
// the soft keyboard, Options rows) and text_trace's set_text (texts put in place of the game's own: item sets).
// Texts built at run time go through tr_fmt with a template ("Set {1}: {2}") so the whole sentence is translated.
#pragma once

#include <initializer_list>
#include <string>

namespace mh3u::game {

void set_language(const std::string& code);  // "en" (default) or "ja"
const std::string& language();

// The text in the game's language, else english itself. Line breaks match: a table entry written with \n is found
// for \r\n too, and comes back with the caller's \r\n.
std::string tr(const std::string& english);

// tr(english_template) with {1}, {2}, ... replaced by args (already in the right language).
std::string tr_fmt(const std::string& english_template, std::initializer_list<std::string> args);

}  // namespace mh3u::game
