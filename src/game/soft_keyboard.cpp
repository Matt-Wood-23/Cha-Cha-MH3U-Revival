// The on-screen keyboard (soft_keyboard.h). Built like the settings pages (settings_page.cpp): cGUIObjPolygon copies
// for the panel and the keys (vertex colours AABBGGRR), cGUIObjMessage copies for the texts, drawn through the
// template message's instance with a draw priority above the whole GUI's (so the keyboard is over everything, see
// draw_hook), each with its own copy (draws are deferred). The copies' templates come from the screen under it: a
// polygon, and the message lowest on the screen (the help line, plain white text). Input: the pad words of sAppPad right after the pad update (then cleared, so the
// screen under the keyboard sees no presses) and the menu pointer (menu_mouse.h, set_overlay_hook).
#include "soft_keyboard.h"
#include "game_addr.h"

#include "gui_util.h"
#include "lang.h"
#include "menu_mouse.h"
#include "widescreen.h"
#include "guest_memory.h"
#include "ppc_context.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdio>
#include <chrono>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace mh3u::game {
namespace {

constexpr uint32_t kPolygonVtable = G(0x100A7E50), kPolygonSize = 0xE0;
// title-menu sounds (the start menu's screens, as settings_page.cpp plays them): cursor move, choose
constexpr uint32_t kMoveSound = 2, kDecideSound = 0xD, kSoundF1 = G(0x1006EBA0), kSoundF2 = G(0x1006EB54);
// the buttons (VPAD bits, as the game would have read them: host input's bindings and the input script)
constexpr uint32_t kBtnA = 0x8000, kBtnB = 0x4000, kBtnX = 0x2000, kBtnY = 0x1000, kBtnPlus = 0x8, kBtnR = 0x10;
constexpr uint32_t kBtnUp = 0x200 | 0x10000000, kBtnDown = 0x100 | 0x08000000, kBtnRight = 0x400 | 0x20000000,
                   kBtnLeft = 0x800 | 0x40000000;
constexpr int kRepeatDelay = 18, kRepeatEvery = 5;  // frames

// layout, TV pixels (1920 x 1080): the lower third, a grid of kCols keys a row and a bottom row (Shift / mode, Space,
// Delete, OK; widths in key units). The game's notice over the text entry (dimmed with the rest of the screen) ends
// at y 714 on the US name entry, y ~690 on the JP one: the keyboard stays under it.
#if MH3U_JP
// JP: twelve keys a row, five rows. Kana: the gojuon columns (vowels down), ゛ ゜ 小 change the last character typed
// (か -> が, は -> ぱ, つ -> っ, and back); X goes hiragana -> katakana -> abc -> ABC.
constexpr int kCols = 12, kGridRows = 5;
// the bottom row (Shift / mode, Space, Delete, Copy, OK; key units): with the Copy key (there is chat to copy), without
constexpr float kBottomCopy[5] = {2, 3, 2, 2, 3}, kBottomPlain[5] = {3, 3, 3, 0, 3};
constexpr float kPanelX0 = 300, kPanelX1 = 1620, kPanelY0 = 704, kPad = 12, kGap = 6;
constexpr float kFieldH = 44, kKeyH = 42;
constexpr std::u16string_view kKana = u"あかさたなはまやらわ゛、"
                                      u"いきしちにひみ「り・゜。"
                                      u"うくすつぬふむゆるを小！"
                                      u"えけせてねへめ」れ～ー？"
                                      u"おこそとのほもよろん☆♪";
constexpr std::u16string_view kLatin = u"1234567890-="
                                       u"qwertyuiop!?"
                                       u"asdfghjkl'\":"
                                       u"zxcvbnm,./()"
                                       u"&@#%+*_;~[]$";  // no < >: the game's text markup starts with <
static_assert(kKana.size() == kCols * kGridRows);
constexpr char16_t kDakuten = u'゛', kHandakuten = u'゜', kSmall = u'小';
// a character and its other form, in hiragana (katakana: +0x60); the first pair a character is in decides, so ぱ + ゛
// is ば and ば + ゜ is ぱ
constexpr std::u16string_view kDakutenPairs =
    u"かがきぎくぐけげこごさざしじすずせぜそぞただちぢつづてでとどはばひびふぶへべほぼうゔぱばぴびぷぶぺべぽぼ";
constexpr std::u16string_view kHandakutenPairs = u"はぱひぴふぷへぺほぽばぱびぴぶぷべぺぼぽ";
constexpr std::u16string_view kSmallPairs = u"あぁいぃうぅえぇおぉつっやゃゆゅよょわゎかゕけゖ";
#else
constexpr int kCols = 10, kGridRows = 4;
constexpr float kBottomCopy[5] = {2, 3, 2, 1.5f, 1.5f}, kBottomPlain[5] = {2, 4, 2, 0, 2};
constexpr float kPanelX0 = 300, kPanelX1 = 1620, kPanelY0 = 726, kPad = 14, kGap = 7;
constexpr float kFieldH = 48, kKeyH = 46;
constexpr std::u16string_view kLatin = u"1234567890"
                                       u"qwertyuiop"
                                       u"asdfghjkl'"
                                       u"zxcvbnm,.?";
#endif
constexpr int kGrid = kCols * kGridRows;
static_assert(kLatin.size() == kGrid);
static_assert(kBottomCopy[0] + kBottomCopy[1] + kBottomCopy[2] + kBottomCopy[3] + kBottomCopy[4] == kCols);
static_assert(kBottomPlain[0] + kBottomPlain[1] + kBottomPlain[2] + kBottomPlain[3] + kBottomPlain[4] == kCols);
constexpr int kBottomKeys = 5;
constexpr float kKeyW = (kPanelX1 - kPanelX0 - 2 * kPad - (kCols - 1) * kGap) / kCols;
constexpr float kFieldY0 = kPanelY0 + kPad, kKeysY0 = kFieldY0 + kFieldH + 2 * kGap;
constexpr float kPanelY1 = kKeysY0 + (kGridRows + 1) * kKeyH + kGridRows * kGap + kPad;
// the template text: the width of one character (half-width, and full-width: kana, CJK) and where its top sits against
// the object's y (measured)
float g_char_w = 15.0f, g_wide_w = 23.0f, g_text_dy = -4.0f;

enum Special { kShift = kGrid, kSpace, kDelete, kCopy, kOk, kKeys };
// Copy (the chat log's lines to the PC's clipboard, for a translator): shown when the keyboard comes up over a chat log
// with lines in it (decided once per entry, so the layout stays put)
bool g_copy_key = false;
bool g_copy_decided = false;
size_t g_copy_at = 0;     // the line the next Copy takes (0 the newest; each Copy goes one older, round)
std::string g_note_text;  // over the keyboard for a while: what Copy did
uint32_t g_note_copy = 0, g_note_until = 0;
std::string g_note_shown;
const float* bottom_units() { return g_copy_key ? kBottomCopy : kBottomPlain; }
bool key_shown(int k) { return k < kGrid || bottom_units()[k - kGrid] > 0; }
// what the grid types: kana (JP build) or latin, small or capital
enum Mode { kHiragana, kKatakana, kLower, kUpper };
constexpr Mode kFirstMode = kJpGame ? kHiragana : kLower;
Mode next_mode(Mode m) {
    if (!kJpGame) return m == kLower ? kUpper : kLower;
    return static_cast<Mode>((m + 1) % 4);
}
bool kana_mode(Mode m) { return m == kHiragana || m == kKatakana; }

// AABBGGRR
constexpr uint32_t kDim = 0x70000000, kShadow = 0x40000000, kOutline = 0xFF000000, kRim = 0xFF26374B;
constexpr uint32_t kFaceTop = 0xF61E2A36, kFaceBottom = 0xF60E161E, kFieldFill = 0xC0000000;
constexpr uint32_t kKeyTop = 0xFF2C3A48, kKeyBottom = 0xFF1C2630, kKeySelTop = 0xFF2C9FE8, kKeySelBottom = 0xFF1A78C0;
constexpr uint32_t kCaret = 0xFFE0E0E0;

TextIo g_io;
// Cha-Cha's own entry (ask_text): who gets the answer once the host entry is over
std::function<void(bool, const std::u16string&)> g_ask;
// after an own entry the controller stays the keyboard's until its buttons are let go: the press that confirmed it would
// otherwise reach the screen under it as a new press
bool g_hold_pad = false;
bool g_open = false;
Mode g_mode = kFirstMode;
std::u16string g_text;
size_t g_max = 0;
constexpr int kFirstKey = kJpGame ? 0 : kCols;  // あ, or q
int g_cursor = kFirstKey;
HoverWalk g_walk;
bool g_probe = false;

uint32_t g_prev_buttons = 0;
int g_held_frames = 0;
// GUI copies: made again for every entry (the screen under it, and the objects the copies point into, change), but
// the polygon template, a copy of the first polygon the game draws anywhere (not every screen has one), is kept
uint32_t g_poly_src = 0;
uint32_t g_msg_src = 0;                  // the template message: the lowest one of the last whole frame drawn
uint32_t g_msg_best = 0;                 // this frame's lowest so far
uint32_t g_msg_inst = 0, g_msg_best_inst = 0;  // their instances: the keyboard draws through it (on the TV)
float g_msg_best_y = -1;
uint32_t g_msg_frame = 0;
std::vector<uint32_t> g_rects;           // polygon copies, by slot
std::array<uint32_t, kKeys> g_labels{};  // key label copies
uint32_t g_field = 0, g_count = 0;
std::string g_field_shown, g_count_shown;
Mode g_labels_mode = kFirstMode;
float g_area_caret = -1;  // the caret last given to text_area
std::map<std::string, uint32_t> g_strings;

// the error box (register_error_box): what it shows, its copies (made like the keyboard's, from the same templates)
ErrorIo g_err_io;
bool g_err_open = false;
uint32_t g_err_code = 0;
std::u16string g_err_text, g_err_b1, g_err_b2;
int g_err_cursor = 0;                 // the button chosen (two buttons: left / right moves it)
std::vector<std::string> g_err_lines;  // the code line, then the text broken to fit
std::vector<uint32_t> g_err_line_copies;
std::array<uint32_t, 2> g_err_keys{};
bool g_err_ready = false;  // its copies are made
// layout, TV pixels: a box in the middle of the screen
constexpr float kErrX0 = 460, kErrX1 = 1460, kErrPad = 32, kErrLineH = 46, kErrScale = 1.25f, kErrKeyW = 300, kErrKeyH = 50;
constexpr size_t kErrSlots = 400;  // its rect slots (g_rects), after the keyboard's

uint32_t str(const std::string& s) {
    auto it = g_strings.find(s);
    if (it == g_strings.end()) it = g_strings.emplace(s, gui::guest_string(s)).first;
    return it->second;
}

std::string utf8(const std::u16string& t) {
    std::string s;
    for (char16_t c : t) {
        const uint32_t u = c;
        if (u < 0x80) s += static_cast<char>(u);
        else if (u < 0x800) s += {static_cast<char>(0xC0 | (u >> 6)), static_cast<char>(0x80 | (u & 0x3F))};
        else s += {static_cast<char>(0xE0 | (u >> 12)), static_cast<char>(0x80 | ((u >> 6) & 0x3F)), static_cast<char>(0x80 | (u & 0x3F))};
    }
    return s;
}

std::u16string u16(const std::string& s);  // (below)

// The US font is proportional: each ASCII character's advance (TV px at scale 1, ' ' to '~'), measured 2026-12-06 in
// the keyboard's field (20 of a character typed, the text's span in full-size frame dumps; < and > can't be typed:
// ='s). The flat 15 (the JP font's half-width cell) put the US caret well right of the text.
constexpr float kUsAscii[95] = {
    4.6f,  7.9f,  8.0f,  14.9f, 10.9f, 16.3f, 13.6f, 6.6f,  6.7f,  6.7f,  10.8f, 12.9f, 6.6f,  10.2f, 6.6f,  10.8f,
    10.9f, 10.7f, 10.8f, 10.8f, 10.9f, 10.8f, 10.9f, 10.8f, 10.9f, 10.9f, 6.6f,  6.6f,  14.9f, 14.9f, 14.9f, 10.8f,
    14.9f, 13.6f, 12.3f, 12.2f, 12.9f, 12.2f, 11.6f, 13.6f, 13.0f, 6.7f,  9.5f,  12.9f, 10.9f, 14.9f, 13.0f, 13.6f,
    12.2f, 12.3f, 12.3f, 10.9f, 11.5f, 12.3f, 12.3f, 17.7f, 12.3f, 12.3f, 11.6f, 8.0f,  8.8f,  8.0f,  14.8f, 12.2f,
    7.3f,  10.2f, 10.9f, 9.4f,  11.6f, 10.8f, 8.1f,  10.8f, 11.5f, 6.7f,  5.3f,  10.9f, 6.7f,  16.4f, 10.9f, 10.9f,
    11.5f, 10.9f, 8.8f,  9.5f,  8.1f,  11.5f, 11.6f, 15.7f, 10.9f, 10.9f, 9.4f,  9.4f,  5.3f,  9.4f,  13.6f};

// a text's width (UTF-8). JP: ASCII half-width cells, anything else (kana, CJK, full-width forms) full-width. US: ASCII
// as measured, other letters (accented) about an 'n'.
float text_w(const std::string& s, float scale = 1) {
    float w = 0;
    for (unsigned char c : s) {
        if (c < 0x80) w += kJpGame ? g_char_w : c >= 0x20 && c < 0x7F ? kUsAscii[c - 0x20] : 0.0f;
        else if ((c & 0xC0) != 0x80) w += kJpGame ? g_wide_w : 11.0f;  // a character's first byte
    }
    return w * scale;
}
constexpr float kKeyScale = 1.2f, kFieldScale = 1.35f;

// the character a grid key types in mode m (JP: ゛ ゜ 小 are the keys that change the last one)
char16_t key_char(int k, Mode m) {
#if MH3U_JP
    if (kana_mode(m)) {
        const char16_t c = kKana[static_cast<size_t>(k)];
        return m == kKatakana && c >= 0x3041 && c <= 0x3096 ? static_cast<char16_t>(c + 0x60) : c;
    }
#endif
    char16_t c = kLatin[static_cast<size_t>(k)];
    if (m == kUpper && c >= u'a' && c <= u'z') c = static_cast<char16_t>(c - u'a' + u'A');
    return c;
}

std::string key_label(int k, Mode m) {
    if (k < kGrid) return utf8(std::u16string(1, key_char(k, m)));
    switch (k) {
        case kShift:  // with the button that does it, and the mode it goes to
            switch (next_mode(m)) {
                case kHiragana: return "X かな";
                case kKatakana: return "X カナ";
                case kLower: return "X  abc";
                default: return "X  ABC";
            }
        case kSpace: return "Y  Space";
        case kDelete: return "B  Delete";
        case kCopy: return "R  Copy";
        default: return "+  OK";
    }
}

struct Box {
    float x0, y0, x1, y1;
    bool has(float x, float y) const { return x >= x0 && x < x1 && y >= y0 && y < y1; }
};
Box key_box(int k) {
    if (k < kGrid) {
        const float x = kPanelX0 + kPad + static_cast<float>(k % kCols) * (kKeyW + kGap),
                    y = kKeysY0 + static_cast<float>(k / kCols) * (kKeyH + kGap);
        return {x, y, x + kKeyW, y + kKeyH};
    }
    const float* units_of = bottom_units();
    float x = kPanelX0 + kPad;
    for (int i = 0; i < k - kGrid; ++i) x += units_of[i] * kKeyW + units_of[i] * kGap;
    const float units = units_of[k - kGrid];
    const float w = units > 0 ? units * kKeyW + (units - 1) * kGap : 0, y = kKeysY0 + kGridRows * (kKeyH + kGap);
    return {x, y, x + w, y + kKeyH};
}
int key_at(float x, float y) {
    for (int k = 0; k < kKeys; ++k)
        if (key_shown(k) && key_box(k).has(x, y)) return k;
    return -1;
}

// the d-pad over the keys: rows of kCols, the bottom row's 4 keys under their columns
int step_cursor(int k, uint32_t dirs) {
    constexpr int kLastRow = kGrid - kCols;
    const float* units = bottom_units();
    const auto col_of = [units](int key) {  // the column a key covers (its left one)
        if (key < kGrid) return key % kCols;
        float c = 0;
        for (int i = 0; i < key - kGrid; ++i) c += units[i];
        return static_cast<int>(c);
    };
    const auto bottom_at = [units](int col) {
        float c = 0;
        for (int i = 0; i < kBottomKeys; ++i) {
            c += units[i];
            if (units[i] > 0 && static_cast<float>(col) < c) return kGrid + i;
        }
        return static_cast<int>(kOk);
    };
    const auto bottom_step = [](int key, int d) {  // the next shown key along the bottom row, round
        do key = kGrid + (key - kGrid + d + kBottomKeys) % kBottomKeys;
        while (!key_shown(key));
        return key;
    };
    if (dirs & 4) k = k < kGrid ? k / kCols * kCols + (k % kCols + kCols - 1) % kCols : bottom_step(k, -1);
    else if (dirs & 8) k = k < kGrid ? k / kCols * kCols + (k % kCols + 1) % kCols : bottom_step(k, 1);
    else if (dirs & 1) k = k < kCols ? bottom_at(k) : k < kGrid ? k - kCols : kLastRow + col_of(k);
    else if (dirs & 2) k = k < kLastRow ? k + kCols : k < kGrid ? bottom_at(k % kCols) : col_of(k);
    return k;
}

void type(char16_t c) {
    if (!g_max || g_text.size() < g_max) g_text += c;
    if (g_io.set) g_io.set(g_text);
}

#if MH3U_JP
// c's other form from pairs (hiragana pairs, used for katakana too); c itself if it has none. Hiragana ゔ ゕ ゖ are left
// out (the game's font may not have them): katakana only.
char16_t other_form(std::u16string_view pairs, char16_t c) {
    const bool kata = c >= 0x30A1 && c <= 0x30F6;
    const char16_t h = kata ? static_cast<char16_t>(c - 0x60) : c;
    const size_t i = pairs.find(h);
    if (i == std::u16string_view::npos) return c;
    const char16_t o = pairs[i ^ 1];
    if (!kata && (o == u'ゔ' || o == u'ゕ' || o == u'ゖ')) return c;
    return kata ? static_cast<char16_t>(o + 0x60) : o;
}
#endif

void press(int k) {
    if (k < kGrid) {
        const char16_t c = key_char(k, g_mode);
#if MH3U_JP
        if (c == kDakuten || c == kHandakuten || c == kSmall) {  // the last character typed changes
            if (!g_text.empty()) {
                g_text.back() = other_form(c == kDakuten ? kDakutenPairs : c == kHandakuten ? kHandakutenPairs : kSmallPairs,
                                           g_text.back());
                if (g_io.set) g_io.set(g_text);
            }
            return;
        }
#endif
        type(c);
    } else if (k == kShift) {
        g_mode = next_mode(g_mode);
    } else if (k == kSpace) {
        type(kana_mode(g_mode) ? u'　' : u' ');  // kana: a full-width space
    } else if (k == kDelete) {
        if (!g_text.empty()) g_text.pop_back();
        if (g_io.set) g_io.set(g_text);
    } else if (g_io.finish) {
        g_io.finish(true);
    }
}

// MH3U_KBD_ASK=<seconds> (tests): an entry of our own that many seconds after the first frame, over whatever is up
void dev_ask() {
    static const double at = [] {
        char* v = nullptr;
        size_t n = 0;
        const double s = _dupenv_s(&v, &n, "MH3U_KBD_ASK") == 0 && v ? std::atof(v) : 0;
        std::free(v);
        return s;
    }();
    static const auto start = std::chrono::steady_clock::now();
    static bool done = false;
    if (at <= 0 || done || std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < at) return;
    done = ask_text(u"", 12, [](bool, const std::u16string&) {});
}

bool error_active();

bool active() {
    dev_ask();
    const bool err = error_active();
    if (g_ask) {
        std::u16string answer;
        bool confirmed = false;
        if (g_io.result && g_io.result(answer, confirmed)) {
            const auto done = std::move(g_ask);
            g_ask = nullptr;
            if (g_io.end) g_io.end();
            g_hold_pad = true;
            done(confirmed, answer);
        }
    }
    std::u16string text;
    size_t max = 0;
    const bool waiting = g_io.waiting && g_io.waiting(text, max);
    if (waiting != g_open) {
        g_open = waiting;
        // copies of the last entry's screen are not used again: their texts go back to the GUI's pool
        for (uint32_t c : g_labels) gui::drop_message(c);
        gui::drop_message(g_field), gui::drop_message(g_count), gui::drop_message(g_note_copy);
        g_note_copy = 0, g_note_text.clear(), g_note_shown.clear();
        g_copy_decided = false, g_copy_key = false, g_copy_at = 0;
        if (!g_err_open) g_msg_src = g_msg_best = g_msg_inst = g_msg_best_inst = 0, g_msg_best_y = -1;  // (the box's in use)
        g_prev_buttons = g_io.buttons ? g_io.buttons() : 0;  // the press that opened it is not a key press
        g_rects.clear();
        g_labels.fill(0);
        g_field = g_count = 0;
        g_field_shown.clear(), g_count_shown.clear();
        g_labels_mode = g_mode = kFirstMode;
        g_cursor = kFirstKey;
        g_area_caret = -1;
        g_walk.reset();
        if (g_io.own_controller) g_io.own_controller(waiting || g_hold_pad || g_err_open);
        std::printf("soft keyboard: %s (frame %u)\n", waiting ? "up" : "down", menu_frame());
    }
    if (waiting) g_text = text, g_max = max;
    if (g_hold_pad && !waiting && !g_err_open && !(g_io.buttons ? g_io.buttons() : 0)) {
        g_hold_pad = false;
        if (g_io.own_controller) g_io.own_controller(false);
    }
    return waiting || err;
}

// A copy of the template showing s, its text's top at the object's y whatever the template does. A message's text sits
// in a box (+0xD0 wide, +0xD4 high floats) the anchor (cGUIObj2D +0xA0: bits 28-29 horizontal, 30-31 vertical) puts
// against x, y, and some templates centre their text in that box: the help lines of the item box and the JP village
// menu (0x4FF00000: the box centred on y, and 0 high, so the text centred on y) put every label half a line high.
// Each takes a box at the top left, one line high (the font's height, +0xCC), where any alignment of one line in it
// is the same; tested (the JP village menu): top anchor alone or the height alone still half a line high, both right.
// The copy keeps them for later texts (set_clone_text lays out again).
std::vector<std::pair<uint32_t, uint32_t>> g_poke;  // MH3U_KBD_POKE=<off>=<word>,... (hex): set on every copy (dev)
uint32_t label_copy(ppc::Context& ctx, uint8_t* base, uint32_t s) {
    const uint32_t c = gui::clone_message(ctx, base, g_msg_src, s);
    if (!c) return 0;
    const uint32_t flags = ppc::ld32(base, c + 0xA0) & 0x0FFFFFFFu;
    const uint32_t line = std::bit_cast<uint32_t>(static_cast<float>(ppc::ld32(base, c + 0xCC)));
    if (ppc::ld32(base, c + 0xA0) != flags || ppc::ld32(base, c + 0xD4) != line || !g_poke.empty()) {
        ppc::st32(base, c + 0xA0, flags);
        ppc::st32(base, c + 0xD4, line);
        for (const auto& [off, word] : g_poke) ppc::st32(base, c + off, word);
        gui::set_clone_text(ctx, base, c, s);
    }
    return c;
}

// A copy showing a long text (the error box's lines, Copy's note): the game squeezes a text into its box's width (+0xD0),
// and the template's box (a short help line on the US screens) is narrower than these, so the copy gets a box as wide
// as the text (a fifth over the estimate: the font is proportional, text_w generous). Left-aligned in it.
void set_wide_text(ppc::Context& ctx, uint8_t* base, uint32_t c, const std::string& s) {
    if (!c) return;
    const float sx = g_msg_src ? std::bit_cast<float>(ppc::ld32(base, g_msg_src + 0x10)) : 1.0f;
    const float w = (text_w(s) * 1.2f + 20) / (sx > 0.05f ? sx : 1.0f);
    ppc::st32(base, c + 0xD0, std::bit_cast<uint32_t>(w));
    gui::set_clone_text(ctx, base, c, str(s));
}
uint32_t wide_copy(ppc::Context& ctx, uint8_t* base, const std::string& s) {
    const uint32_t c = label_copy(ctx, base, str(s));
    set_wide_text(ctx, base, c, s);
    return c;
}

// the copies' texts (outside the draw: set here, in the step)
void update_texts(ppc::Context& ctx, uint8_t* base) {
    if (!g_msg_src) return;
    for (int k = 0; k < kKeys; ++k)
        if (!g_labels[static_cast<size_t>(k)]) g_labels[static_cast<size_t>(k)] = label_copy(ctx, base, str(key_label(k, g_mode)));
    if (g_labels_mode != g_mode) {
        g_labels_mode = g_mode;
        for (int k = 0; k <= kShift; ++k) gui::set_clone_text(ctx, base, g_labels[static_cast<size_t>(k)], str(key_label(k, g_mode)));
    }
    const std::string field = utf8(g_text), count = g_max ? std::to_string(g_text.size()) + "/" + std::to_string(g_max) : "";
    // (a box as wide as the text: a full US line was squeezed into the template's)
    if (!g_field) g_field = wide_copy(ctx, base, field.empty() ? " " : field), g_field_shown = field;
    else if (field != g_field_shown) set_wide_text(ctx, base, g_field, field.empty() ? " " : field), g_field_shown = field;
    if (!g_count) g_count = label_copy(ctx, base, str(count.empty() ? " " : count)), g_count_shown = count;
    else if (count != g_count_shown) gui::set_clone_text(ctx, base, g_count, str(count.empty() ? " " : count)), g_count_shown = count;
    // Copy's note, cut to the panel's width
    std::string shown_note = g_note_text;
    if (text_w(shown_note) > kPanelX1 - kPanelX0 - 60) {
        std::u16string t = u16(shown_note);
        while (!t.empty() && text_w(utf8(t) + "...") > kPanelX1 - kPanelX0 - 60) t.pop_back();
        shown_note = utf8(t) + "...";
    }
    if (!shown_note.empty() && !g_note_copy) g_note_copy = wide_copy(ctx, base, shown_note), g_note_shown = shown_note;
    else if (g_note_copy && shown_note != g_note_shown && !shown_note.empty())
        set_wide_text(ctx, base, g_note_copy, shown_note), g_note_shown = shown_note;
    // a PC IME's windows at the field, by the caret
    const float caret = 24 + text_w(g_field_shown, kFieldScale);
    if (g_io.text_area && caret != g_area_caret) {
        g_area_caret = caret;
        g_io.text_area(kPanelX0 + kPad, kFieldY0, kPanelX1 - kPanelX0 - 2 * kPad, kFieldH, caret);
    }
}

// ---- Copy: the chat log's lines to the clipboard ----
// The chat log (sID +0x10700: 36 entries of 0x168 bytes, the next one written at index sID +0x106F8; an entry: +0x00
// in use, +0x02 the sender's name (25 bytes UTF-8), +0x4C the line (151 bytes UTF-8, with \n where the log breaks it
// for display), +0x160 its kind: 7 join / leave notices and 8 "chat restricted" are left out). Read 2026-12-06 (the
// chat-paste investigation, US and JP alike).
constexpr uint32_t kSID = G(0x10314578);
struct ChatLine {
    std::string name, text;
};

std::string guest_cstr(uint8_t* base, uint32_t a, size_t max) {
    std::string s;
    for (size_t i = 0; i < max && base[a + i]; ++i) s += static_cast<char>(base[a + i]);
    return s;
}

// as a translator wants it: one line, no markup (<COLO ...> ... tags), &<; &>; back to < >
std::string plain_line(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r' || s[i] == '\n') continue;
        if (s.compare(i, 3, "&<;") == 0) out += '<', i += 2;
        else if (s.compare(i, 3, "&>;") == 0) out += '>', i += 2;
        else if (s[i] == '<') {
            const size_t end = s.find('>', i);
            if (end == std::string::npos) break;
            i = end;
        } else out += s[i];
    }
    return out;
}

std::vector<ChatLine> chat_lines(uint8_t* base) {  // newest first
    std::vector<ChatLine> out;
    const uint32_t sid = ppc::ld32(base, kSID);
    if (!sid) return out;
    const uint32_t next = ppc::ld32(base, sid + 0x106F8);
    if (next >= 36) return out;
    for (uint32_t i = 0; i < 36; ++i) {
        const uint32_t e = sid + 0x10700 + (next + 35 - i) % 36 * 0x168;
        const uint32_t kind = ppc::ld32(base, e + 0x160);
        if (!base[e] || kind == 7 || kind == 8) continue;
        ChatLine l{guest_cstr(base, e + 0x02, 25), plain_line(guest_cstr(base, e + 0x4C, 151))};
        if (!l.text.empty()) out.push_back(std::move(l));
    }
    return out;
}

void note(const std::string& s) {
    g_note_text = s;
    g_note_until = menu_frame() + 240;
}

void copy_chat_line(uint8_t* base) {
    const std::vector<ChatLine> lines = chat_lines(base);
    if (lines.empty()) return note(tr("No chat line to copy."));
    if (g_copy_at >= lines.size()) g_copy_at = 0;
    const ChatLine& l = lines[g_copy_at];
    if (g_io.clipboard) g_io.clipboard(l.text);
    std::printf("soft keyboard: copied chat line %zu of %zu\n", g_copy_at + 1, lines.size());  // (no chat text in the log)
    note(tr_fmt("Copied {1}/{2}: {3}", {std::to_string(g_copy_at + 1), std::to_string(lines.size()),
                                         l.name.empty() ? l.text : l.name + ": " + l.text}));
    ++g_copy_at;
}

// ---- the error box ----
std::u16string u16(const std::string& s) {  // UTF-8 -> UTF-16 (the BMP: all the game's fonts have)
    std::u16string out;
    for (size_t i = 0; i < s.size();) {
        uint32_t u = static_cast<unsigned char>(s[i++]);
        int extra = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : u >= 0xC0 ? 1 : 0;
        if (extra) u &= 0x3Fu >> extra;
        for (; extra && i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80; --extra) u = (u << 6) | (s[i++] & 0x3F);
        if (u < 0x10000) out += static_cast<char16_t>(u);
    }
    return out;
}

// t in lines no wider than w at the box's scale: broken at a space where the line has one, else anywhere (kana, CJK)
std::vector<std::string> wrap(const std::u16string& t, float w) {
    std::vector<std::string> out;
    std::u16string line;
    for (char16_t c : t) {
        if (c == u'\r') continue;
        if (c == u'\n') {
            out.push_back(utf8(line)), line.clear();
            continue;
        }
        line += c;
        if (text_w(utf8(line), kErrScale) <= w) continue;
        const size_t sp = line.rfind(u' ');
        const size_t cut = sp != std::u16string::npos && sp > 0 ? sp : line.size() - 1;
        out.push_back(utf8(line.substr(0, cut)));
        line.erase(0, sp != std::u16string::npos && sp > 0 ? cut + 1 : cut);
    }
    if (!line.empty()) out.push_back(utf8(line));
    return out;
}

// Words for codes the game shows alone (a console's system has text for every code; these are the ones met and
// understood here).
std::string error_words(uint32_t code) {
    switch (code) {
        // the game's check of typed text: 6+ digits (chat lines, hunter names; tested 2026-12-06)
        case 1990115: return "Text with 6 or more numbers in it can't be used.";
        default: return "";
    }
}

void err_layout() {
    g_err_lines.clear();
    if (g_err_code) {
        char b[16];
        std::snprintf(b, sizeof b, "%03u-%04u", g_err_code / 10000 % 1000, g_err_code % 10000);
        g_err_lines.push_back(tr_fmt("Error Code: {1}", {b}));
    }
    std::u16string words = g_err_text;
    if (words.empty() && !error_words(g_err_code).empty()) words = u16(tr(error_words(g_err_code)));
    for (const std::string& l : wrap(words, kErrX1 - kErrX0 - 2 * kErrPad)) g_err_lines.push_back(l);
    if (g_err_lines.empty()) g_err_lines.push_back(tr("An error occurred."));
}

int err_keys() { return g_err_b2.empty() ? 1 : 2; }
std::string err_key_label(int k) {
    if (k == 0 && g_err_b1.empty()) return "A  OK";
    return utf8(k ? g_err_b2 : g_err_b1);
}
float err_h() { return 2 * kErrPad + static_cast<float>(g_err_lines.size()) * kErrLineH + 20 + kErrKeyH; }
float err_y0() { return 540 - err_h() / 2; }
Box err_key_box(int k) {
    const int n = err_keys();
    constexpr float kSpace = 30;
    const float x = 960 - (static_cast<float>(n) * kErrKeyW + static_cast<float>(n - 1) * kSpace) / 2 + static_cast<float>(k) * (kErrKeyW + kSpace);
    const float y1 = err_y0() + err_h() - kErrPad;
    return {x, y1 - kErrKeyH, x + kErrKeyW, y1};
}

void err_drop_copies() {
    for (uint32_t c : g_err_line_copies) gui::drop_message(c);
    for (uint32_t c : g_err_keys) gui::drop_message(c);
    g_err_line_copies.clear();
    g_err_keys.fill(0);
    g_err_ready = false;
}

// Called every frame (from active()): the error the game shows, if any. True while one is up.
bool error_active() {
    uint32_t code = 0;
    std::u16string t, b1, b2;
    const bool up = g_err_io.showing && g_err_io.showing(code, t, b1, b2);
    const bool changed = up && g_err_open && (code != g_err_code || t != g_err_text || b1 != g_err_b1 || b2 != g_err_b2);
    if (up == g_err_open && !changed) return up;
    err_drop_copies();
    if (up != g_err_open) {
        g_err_open = up;
        if (!g_open) g_msg_src = g_msg_best = g_msg_inst = g_msg_best_inst = 0, g_msg_best_y = -1;  // templates afresh
        g_prev_buttons = g_io.buttons ? g_io.buttons() : 0;  // a button already held is not an answer
        if (!up) g_hold_pad = true;  // the press that answered it stays the box's until let go
        if (g_io.own_controller) g_io.own_controller(up || g_open || g_hold_pad);
        std::printf("error box: %s (frame %u)\n", up ? "up" : "down", menu_frame());
    }
    if (up) {
        g_err_code = code, g_err_text = t, g_err_b1 = b1, g_err_b2 = b2, g_err_cursor = 0;
        err_layout();
    }
    return up;
}

void err_texts(ppc::Context& ctx, uint8_t* base) {
    if (!g_msg_src) return;
    g_err_line_copies.resize(g_err_lines.size(), 0);
    for (size_t i = 0; i < g_err_lines.size(); ++i)
        if (!g_err_line_copies[i]) g_err_line_copies[i] = wide_copy(ctx, base, g_err_lines[i]);
    for (int k = 0; k < err_keys(); ++k)
        if (!g_err_keys[static_cast<size_t>(k)]) g_err_keys[static_cast<size_t>(k)] = label_copy(ctx, base, str(err_key_label(k)));
    g_err_ready = true;
}

void err_step(ppc::Context& ctx, uint8_t* base) {
    const uint32_t held = g_io.buttons ? g_io.buttons() : 0, pressed = held & ~g_prev_buttons;
    g_prev_buttons = held;
    if (err_keys() == 2 && (pressed & (kBtnLeft | kBtnRight))) {
        g_err_cursor ^= 1;
        gui::play_sound(ctx, base, 8, kMoveSound, kSoundF1, kSoundF2);
    }
    bool chosen = pressed & kBtnA;
    if (float x = 0, y = 0; menu_pointer(x, y)) {
        int hit = -1;
        for (int k = 0; k < err_keys(); ++k)
            if (err_key_box(k).has(x, y)) hit = k;
        if (hit >= 0 && hit != g_err_cursor) g_err_cursor = hit;
        while (menu_click())
            if (hit >= 0) g_err_cursor = hit, chosen = true;
    }
    if (chosen && g_err_io.decide) {
        gui::play_sound(ctx, base, 8, kDecideSound, kSoundF1, kSoundF2);
        g_err_io.decide(g_err_cursor);
    }
    err_texts(ctx, base);
}

void step(ppc::Context& ctx, uint8_t* base) {
    if (g_err_open) return err_step(ctx, base);  // the error box goes first (the keyboard under it waits)
    if (!g_copy_decided) {  // the Copy key: if the chat log has lines as the keyboard comes up
        g_copy_decided = true;
        g_copy_key = g_io.clipboard && !chat_lines(base).empty();
    }
    const uint32_t held = g_io.buttons ? g_io.buttons() : 0, pressed = held & ~g_prev_buttons;
    g_prev_buttons = held;
    if (g_probe && pressed) std::printf("soft keyboard: pressed %08X\n", pressed);
    // directions: on the press, then repeating while held
    const uint32_t dir_bits = held & (kBtnUp | kBtnDown | kBtnLeft | kBtnRight);
    g_held_frames = dir_bits ? g_held_frames + 1 : 0;
    const bool repeat = g_held_frames > kRepeatDelay && (g_held_frames - kRepeatDelay) % kRepeatEvery == 0;
    const uint32_t moving = pressed & dir_bits ? pressed & dir_bits : repeat ? dir_bits : 0;
    const int before = g_cursor;
    if (moving)
        g_cursor = step_cursor(g_cursor, (moving & kBtnUp ? 1u : 0u) | (moving & kBtnDown ? 2u : 0u) | (moving & kBtnLeft ? 4u : 0u) |
                                             (moving & kBtnRight ? 8u : 0u));
    bool chosen = pressed & kBtnA;
    if (float x = 0, y = 0; menu_pointer(x, y)) {
        const int hit = key_at(x, y);
        if (const int d = g_walk.step(x, y, hit, g_cursor)) g_cursor += d;
        while (menu_click())
            if (hit >= 0) g_cursor = hit, chosen = true;
    }
    if (g_cursor != before) gui::play_sound(ctx, base, 8, kMoveSound, kSoundF1, kSoundF2);
    if (chosen && g_cursor == kCopy) {
        gui::play_sound(ctx, base, 8, kDecideSound, kSoundF1, kSoundF2);
        copy_chat_line(base);
    } else if (chosen) {
        gui::play_sound(ctx, base, 8, kDecideSound, kSoundF1, kSoundF2);
        press(g_cursor);
    } else if ((pressed & kBtnR) && g_copy_key) {
        gui::play_sound(ctx, base, 8, kDecideSound, kSoundF1, kSoundF2);
        copy_chat_line(base);
    } else if (pressed & kBtnB) {
        gui::play_sound(ctx, base, 8, kMoveSound, kSoundF1, kSoundF2);
        press(kDelete);
    } else if (pressed & kBtnX) {
        gui::play_sound(ctx, base, 8, kMoveSound, kSoundF1, kSoundF2);
        press(kShift);
    } else if (pressed & kBtnY) {
        gui::play_sound(ctx, base, 8, kMoveSound, kSoundF1, kSoundF2);
        press(kSpace);
    } else if (pressed & kBtnPlus) {
        gui::play_sound(ctx, base, 8, kDecideSound, kSoundF1, kSoundF2);
        press(kOk);
    }
    update_texts(ctx, base);
}

// one of our rects, slot i
void rect(ppc::Context& ctx, uint8_t* base, uint32_t carrier, size_t i, float x0, float y0, float x1, float y1, uint32_t top, uint32_t bottom) {
    if (i >= g_rects.size()) g_rects.resize(i + 1, 0);
    if (!g_rects[i]) g_rects[i] = gui::clone_object(base, g_poly_src, kPolygonSize);
    const uint32_t r = g_rects[i];
    if (!r) return;
    ppc::st32(base, r + 0x10, std::bit_cast<uint32_t>(1.0f));  // no scale / rotation of the original
    ppc::st32(base, r + 0x24, std::bit_cast<uint32_t>(1.0f));
    ppc::st32(base, r + 0x40, std::bit_cast<uint32_t>(x0));
    ppc::st32(base, r + 0x44, std::bit_cast<uint32_t>(y0));
    ppc::st32(base, r + 0xC0, std::bit_cast<uint32_t>(x1 - x0));
    ppc::st32(base, r + 0xC4, std::bit_cast<uint32_t>(y1 - y0));
    ppc::st32(base, r + 0xB0, top), ppc::st32(base, r + 0xB4, top);
    ppc::st32(base, r + 0xB8, bottom), ppc::st32(base, r + 0xBC, bottom);
    gui::draw_object(ctx, base, carrier, r);
}

// a text copy at x, y (its top left), scale times the template's size
float g_base_sx = 1, g_base_sy = 1;  // the template's own scale
constexpr float kTextH = 24;         // the template's capital height at scale 1 (measured), for centring
void text(ppc::Context& ctx, uint8_t* base, uint32_t carrier, uint32_t m, float x, float y, float scale = 1) {
    if (!m) return;
    ppc::st32(base, m + 0x10, std::bit_cast<uint32_t>(g_base_sx * scale));
    ppc::st32(base, m + 0x24, std::bit_cast<uint32_t>(g_base_sy * scale));
    ppc::st32(base, m + 0x40, std::bit_cast<uint32_t>(x));
    ppc::st32(base, m + 0x44, std::bit_cast<uint32_t>(y + g_text_dy * scale));
    gui::draw_object(ctx, base, carrier, m);
}

void draw_keyboard(ppc::Context& ctx, uint8_t* base, uint32_t carrier) {
    size_t n = 0;
    rect(ctx, base, carrier, n++, 0, 0, 1920, 1080, kDim, kDim);  // the screen under it, dimmed
    rect(ctx, base, carrier, n++, kPanelX0 + 6, kPanelY0 + 10, kPanelX1 + 12, kPanelY1 + 16, kShadow, kShadow);
    rect(ctx, base, carrier, n++, kPanelX0 - 6, kPanelY0 - 6, kPanelX1 + 6, kPanelY1 + 6, kOutline, kOutline);
    rect(ctx, base, carrier, n++, kPanelX0 - 2, kPanelY0 - 2, kPanelX1 + 2, kPanelY1 + 2, kRim, kRim);
    rect(ctx, base, carrier, n++, kPanelX0 + 2, kPanelY0 + 2, kPanelX1 - 2, kPanelY1 - 2, kOutline, kOutline);
    rect(ctx, base, carrier, n++, kPanelX0 + 4, kPanelY0 + 4, kPanelX1 - 4, kPanelY1 - 4, kFaceTop, kFaceBottom);
    // the text field, its text, a caret and the count
    const float fx0 = kPanelX0 + kPad, fx1 = kPanelX1 - kPad;
    rect(ctx, base, carrier, n++, fx0, kFieldY0, fx1, kFieldY0 + kFieldH, kFieldFill, kFieldFill);
    rect(ctx, base, carrier, n++, fx0, kFieldY0 + kFieldH - 2, fx1, kFieldY0 + kFieldH, kRim, kRim);
    const float ty = kFieldY0 + (kFieldH - kTextH * kFieldScale) / 2;
    text(ctx, base, carrier, g_field, fx0 + 20, ty, kFieldScale);
    const float caret_x = fx0 + 24 + text_w(g_field_shown, kFieldScale);
    const bool blink = (menu_frame() / 20) % 2 == 0;
    if (blink) rect(ctx, base, carrier, n, caret_x, ty - 2, caret_x + 3, ty + kTextH * kFieldScale + 2, kCaret, kCaret);
    ++n;
    text(ctx, base, carrier, g_count, fx1 - 20 - text_w(g_count_shown), kFieldY0 + (kFieldH - kTextH) / 2);
    // Copy's note over the panel (a while after a Copy)
    if (g_note_copy && !g_note_shown.empty() && menu_frame() < g_note_until) {
        const float w = text_w(g_note_shown) + 40, y1 = kPanelY0 - 12;
        rect(ctx, base, carrier, n, 960 - w / 2, y1 - kFieldH, 960 + w / 2, y1, kFieldFill, kFieldFill);
        text(ctx, base, carrier, g_note_copy, 960 - text_w(g_note_shown) / 2, y1 - kFieldH + (kFieldH - kTextH) / 2);
    }
    ++n;
    // the keys
    for (int k = 0; k < kKeys; ++k) {
        if (!key_shown(k)) {
            n += 3;  // (its slots stay its own)
            continue;
        }
        const Box b = key_box(k);
        const bool sel = k == g_cursor;
        rect(ctx, base, carrier, n++, b.x0, b.y0, b.x1, b.y1, kOutline, kOutline);
        // a face each for normal and selected: a polygon copy keeps the colours it was first drawn with
        const size_t face = n + (sel ? 1 : 0);
        n += 2;
        rect(ctx, base, carrier, face, b.x0 + 2, b.y0 + 2, b.x1 - 2, b.y1 - 2, sel ? kKeySelTop : kKeyTop, sel ? kKeySelBottom : kKeyBottom);
        const std::string label = key_label(k, g_mode);
        text(ctx, base, carrier, g_labels[static_cast<size_t>(k)], (b.x0 + b.x1 - text_w(label, kKeyScale)) / 2,
             (b.y0 + b.y1 - kTextH * kKeyScale) / 2, kKeyScale);
    }
}

void draw_error(ppc::Context& ctx, uint8_t* base, uint32_t carrier) {
    size_t n = kErrSlots;  // slots of its own: a polygon copy keeps the colours it was first drawn with
    const float x0 = kErrX0, x1 = kErrX1, y0 = err_y0(), y1 = y0 + err_h();
    rect(ctx, base, carrier, n++, 0, 0, 1920, 1080, kDim, kDim);
    rect(ctx, base, carrier, n++, x0 + 6, y0 + 10, x1 + 12, y1 + 16, kShadow, kShadow);
    rect(ctx, base, carrier, n++, x0 - 6, y0 - 6, x1 + 6, y1 + 6, kOutline, kOutline);
    rect(ctx, base, carrier, n++, x0 - 2, y0 - 2, x1 + 2, y1 + 2, kRim, kRim);
    rect(ctx, base, carrier, n++, x0 + 2, y0 + 2, x1 - 2, y1 - 2, kOutline, kOutline);
    rect(ctx, base, carrier, n++, x0 + 4, y0 + 4, x1 - 4, y1 - 4, kFaceTop, kFaceBottom);
    for (size_t i = 0; i < g_err_lines.size() && i < g_err_line_copies.size(); ++i)
        text(ctx, base, carrier, g_err_line_copies[i], 960 - text_w(g_err_lines[i], kErrScale) / 2,
             y0 + kErrPad + static_cast<float>(i) * kErrLineH + (kErrLineH - kTextH * kErrScale) / 2, kErrScale);
    for (int k = 0; k < err_keys(); ++k) {
        const Box b = err_key_box(k);
        const bool sel = k == g_err_cursor;
        rect(ctx, base, carrier, n++, b.x0, b.y0, b.x1, b.y1, kOutline, kOutline);
        const size_t face = n + (sel ? 1 : 0);
        n += 2;
        rect(ctx, base, carrier, face, b.x0 + 2, b.y0 + 2, b.x1 - 2, b.y1 - 2, sel ? kKeySelTop : kKeyTop, sel ? kKeySelBottom : kKeyBottom);
        const std::string label = err_key_label(k);
        text(ctx, base, carrier, g_err_keys[static_cast<size_t>(k)], (b.x0 + b.x1 - text_w(label, kKeyScale)) / 2,
             (b.y0 + b.y1 - kTextH * kKeyScale) / 2, kKeyScale);
    }
}

// The GUI's draws are sorted by a priority, not drawn in call order: each GUI unit puts its own (unit +0x14C) in the
// low 27 bits of the render device's +0x1B8 before it draws its tree (e.g. 0x02A724DC; the device is the draw
// context's +4, whose +0x1BC bits 26-30 say the screen: 0 the TV, 1 the GamePad). Drawn with its carrier's priority,
// the keyboard was under every unit above the carrier's (the chat log, over the help line it takes its template
// from); it is drawn with one more than the highest priority the TV's GUI used the frame before.
constexpr uint32_t kPrioMask = 0x07FFFFFF;
uint32_t g_prio_frame = 0;
std::array<uint32_t, 32> g_prio_now{}, g_prio_top{};  // by screen: this frame's highest so far, the frame before's

uint32_t device_of(uint8_t* base, uint32_t dc) { return dc ? ppc::ld32(base, dc + 4) : 0; }
uint32_t screen_of(uint8_t* base, uint32_t dev) { return dev ? (ppc::ld32(base, dev + 0x1BC) >> 26) & 0x1F : 0; }

// MH3U_KBD_PROBE=1: one frame's instance draws every 120 frames (draw context, screen, priority, the messages' box)
void probe_order(ppc::Context& ctx, uint8_t* base, uint32_t inst) {
    const uint32_t dc = ctx.r[4], dev = device_of(base, dc);
    int n = 0;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    gui::each_object(base, ppc::ld32(base, inst + 0xFC), [&](uint32_t o) {
        if (ppc::ld32(base, o) != gui::kMessageVtable) return;
        const float x = std::bit_cast<float>(ppc::ld32(base, o + 0x40)), y = std::bit_cast<float>(ppc::ld32(base, o + 0x44));
        ++n, x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    });
    std::printf("soft keyboard: order f%u inst %08X dc %08X screen %u prio %07X msgs %d (%.0f,%.0f)-(%.0f,%.0f)%s\n",
                menu_frame(), inst, dc, screen_of(base, dev), dev ? ppc::ld32(base, dev + 0x1B8) & kPrioMask : 0, n,
                x0, y0, x1, y1, inst == g_msg_inst ? " CARRIER" : "");
}

bool draw_hook(ppc::Context& ctx, uint8_t* base, uint32_t inst) {
    if (!g_poly_src)
        gui::each_object(base, ppc::ld32(base, inst + 0xFC), [&](uint32_t o) {
            if (!g_poly_src && ppc::ld32(base, o) == kPolygonVtable) g_poly_src = gui::clone_object(base, o, kPolygonSize);
        });
    if (!g_open && !g_err_open) return false;
    const uint32_t frame = menu_frame();
    const bool made = g_err_open ? g_err_ready : g_count != 0;  // the copies of what is up (the error box goes first)
    // templates from the screen under the keyboard (until the copies are made): a polygon, and the message lowest on
    // the screen over a whole frame
    if (!made) {
        if (g_msg_frame != frame) {
            if (g_msg_best) g_msg_src = g_msg_best, g_msg_inst = g_msg_best_inst;
            g_msg_frame = frame, g_msg_best = 0, g_msg_best_y = -1;
        }
        gui::each_object(base, ppc::ld32(base, inst + 0xFC), [&](uint32_t o) {
            if (ppc::ld32(base, o) != gui::kMessageVtable) return;
            const float y = std::bit_cast<float>(ppc::ld32(base, o + 0x44));
            if (y > g_msg_best_y) g_msg_best_y = y, g_msg_best = o, g_msg_best_inst = inst;
        });
    }
    const uint32_t dev = device_of(base, ctx.r[4]), screen = screen_of(base, dev);
    if (frame != g_prio_frame) g_prio_top = g_prio_now, g_prio_now.fill(0), g_prio_frame = frame;
    const uint32_t keep = dev ? ppc::ld32(base, dev + 0x1B8) : 0;
    g_prio_now[screen] = std::max(g_prio_now[screen], keep & kPrioMask);
    if (g_probe && frame % 120 == 0) probe_order(ctx, base, inst);
    // the keyboard goes with the template's instance (the game's last ones are the GamePad's, or hidden: drawn through
    // them, nothing shows on the TV)
    if (inst != g_msg_inst || !g_poly_src || !g_msg_src || !made) return false;
    if (static uint32_t dumped = 0; g_probe && dumped != g_msg_src) {  // the template's words, once per template
        dumped = g_msg_src;
        std::printf("soft keyboard: template %08X:", g_msg_src);
        for (uint32_t o = 0; o < 0x130; o += 4) std::printf("%s%08X", o % 32 ? " " : "\n  ", ppc::ld32(base, g_msg_src + o));
        std::printf("\n");
    }
    g_base_sx = std::bit_cast<float>(ppc::ld32(base, g_msg_src + 0x10));
    g_base_sy = std::bit_cast<float>(ppc::ld32(base, g_msg_src + 0x24));
    gui::draw_original(ctx, base, inst);
    if (dev) ppc::st32(base, dev + 0x1B8, (keep & ~kPrioMask) | std::min(g_prio_top[screen] + 1, kPrioMask));
    set_overlay(true);  // centred on a wide screen, whatever the carrier's place (the chat window's: the left edge)
    if (g_err_open) draw_error(ctx, base, inst);
    else draw_keyboard(ctx, base, inst);
    set_overlay(false);
    if (dev) ppc::st32(base, dev + 0x1B8, keep);
    return true;
}

}  // namespace

bool ask_text(const std::u16string& initial, size_t max, std::function<void(bool, const std::u16string&)> done) {
    if (g_ask || g_open || !g_io.begin || !g_io.result) return false;
    g_ask = std::move(done);
    g_io.begin(initial, max);
    return true;
}

void register_error_box(ErrorIo io) { g_err_io = std::move(io); }

void register_soft_keyboard(TextIo io) {
    g_io = std::move(io);
    if (char* v = nullptr; _dupenv_s(&v, nullptr, "MH3U_KBD_PROBE") == 0 && v) {
        g_probe = *v == '1';
        std::free(v);
    }
    if (char* v = nullptr; _dupenv_s(&v, nullptr, "MH3U_KBD_POKE") == 0 && v) {
        for (char* p = v; *p;) {
            char* e = nullptr;
            const uint32_t off = std::strtoul(p, &e, 16);
            if (*e != '=') break;
            const uint32_t word = std::strtoul(e + 1, &p, 16);
            if (off < 0x130 && off % 4 == 0) g_poke.emplace_back(off, word);
            if (*p == ',') ++p;
            else break;
        }
        std::free(v);
    }
    set_overlay_hook(&active, &step);
    gui::add_draw_hook(&draw_hook);
}

}  // namespace mh3u::game
