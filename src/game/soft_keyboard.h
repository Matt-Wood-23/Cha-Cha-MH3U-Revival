// Cha-Cha's on-screen keyboard (soft_keyboard.cpp): when the game asks for text (the Wii U software keyboard, swkbd:
// a hunter's name, ...) a keyboard drawn with the game's own GUI pieces comes up over the screen. The d-pad / stick
// moves over the keys, A types, B deletes, X shifts (JP build: hiragana / katakana / abc / ABC), Y is a space, + is
// OK; the menu pointer hovers and clicks the keys; the PC keyboard (and its IME) keeps typing into the same text.
// Over a chat log with lines in it, R (the Copy key) puts the newest chat line on the PC's clipboard, each further press
// one line older (for a translator).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

namespace mh3u::game {

// Host input's text entry (runtime/input): the entry the game is waiting for, and its answers.
struct TextIo {
    std::function<bool(std::u16string& text, size_t& max)> waiting;  // true while an entry waits (its text and limit)
    std::function<void(const std::u16string&)> set;                  // the text typed so far
    std::function<void(bool confirm)> finish;                        // OK / cancel
    std::function<void(bool on)> own_controller;  // the controller types (the game reads an idle pad meanwhile)
    std::function<uint32_t()> buttons;            // the buttons held at the last pad read (VPAD bits)
    // where the text shows (TV pixels: the field, the caret's x in it), for a PC IME's composition / candidate windows
    std::function<void(float x, float y, float w, float h, float caret)> text_area;
    // an entry of Cha-Cha's own (ask_text): start one, end it, and its outcome once confirmed or cancelled (true then)
    std::function<void(const std::u16string& initial, size_t max)> begin;
    std::function<void()> end;
    std::function<bool(std::u16string& text, bool& confirmed)> result;
    std::function<void(const std::string& utf8)> clipboard;  // the keyboard's Copy key: a chat line to the PC's clipboard
};
void register_soft_keyboard(TextIo io);
// Cha-Cha's own text entry (an item set's name): the keyboard comes up as for the game's (the PC keyboard and its IME
// type into it too); `done` gets the text once it is confirmed (true) or cancelled (false), on the guest thread the next
// frame. False if an entry is already up. Without a window the text is MH3U_TEXT_INPUT (or "Hunter"), confirmed at once.
bool ask_text(const std::u16string& initial, size_t max, std::function<void(bool confirmed, const std::u16string& text)> done);

// The system error viewer (erreula, runtime/os/applets.cpp): while the game shows an error, a box with its code and text
// comes up over the screen (the keyboard's pieces); A (or Enter, or a click) presses its button, left / right choose
// between two. The game then closes it and goes on, as on the console.
struct ErrorIo {
    // true while an error waits for its button: the code (e.g. 1990115 = 199-0115; 0 none), the game's own text (empty
    // for a code alone), its button labels (empty: OK)
    std::function<bool(uint32_t& code, std::u16string& text, std::u16string& button1, std::u16string& button2)> showing;
    std::function<void(int button)> decide;  // 0 the first (or only) button, 1 the second
};
void register_error_box(ErrorIo io);

}  // namespace mh3u::game
