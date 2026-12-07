#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace mh3u::input {

// Cleans UTF-8 clipboard text for insertion into an active text entry:
// - turns tabs, CR, LF and space-like separators into single spaces, collapses
//   runs of spaces (including across dropped characters), and trims leading and
//   trailing spaces;
// - drops control characters, markup angle brackets (< and >), non-BMP code
//   points (emoji, etc.), and characters the target build's font cannot show;
// - in the JP build, converts half-width katakana (U+FF61..U+FF9F, including
//   voiced/semi-voiced marks) to full-width katakana, matching the game's own
//   text normaliser (sub_0211BDC4 / JP sub_0211D2EC);
// - cuts the result to fit max_len UTF-16 code units, counting existing_len
//   already in the entry (max_len == 0 means unlimited).
std::u16string clean_paste_text(std::string_view utf8, size_t existing_len, size_t max_len, bool jp);

}  // namespace mh3u::input
