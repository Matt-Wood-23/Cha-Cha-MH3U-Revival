// Live control for automated tests: MH3U_CONTROL=<file>. Unlike MH3U_INPUT_SCRIPT (fixed when the game starts), a test
// appends lines to the file while the game runs, so it can wait for something (a server log line, a value in guest
// memory) before the next press. The file is checked on every pad read and each new line starts at once.
//
// A line is one or more steps separated by ';', run one after another (each press, then a gap of kGap ticks, then
// the next): "DOWN 2;DOWN 2;A" = three separate presses, so a menu sees three triggers.
//   A | B | ... | UP | DOWN | LEFT | RIGHT | PLUS | MINUS | L | R | ZL | ZR [frames]   buttons, '|' joins several
//       (A|R 10); LSTICK_UP / _DOWN / _LEFT / _RIGHT and RSTICK_... push a stick fully. Held for `frames`
//       input-script ticks (default 4: swaps, or 1/60 s with MH3U_INPUT_CLOCK=time).
//   stick <x> <y> [frames]     the left stick at x, y (-1..1, y up); rstick <x> <y> [frames] the right one
//   <part> & <part> & ...      parts held AT ONCE (one step): each part is a button press or a stick step, optionally
//                              led by @N = starts N ticks into the step; the step ends when its last part does.
//                              E.g. "R 180 & @150 LSTICK_UP 500 & @480 X 6": R held, the stick from tick 150, X at 480.
//   wait <n>                   n ticks more before the next step
//   untilmenu <buttons> [max] [every]   presses <buttons> (2 ticks) every `every` ticks (default 8, at least 4) while
//                              no menu is open, at most `max` times (default 20); decided each tick in here, so no
//                              press lands on a menu that has just opened. Ends the line. Status `until`: presses made,
//                              bit 31 set if it ran out without a menu (busy stays 1 while it runs).
//   type <hex> | paste <hex>   into the open text entry (the swkbd, src/game/soft_keyboard.cpp): UTF-8 given as hex
//                              (so spaces, tabs, ';' and newlines get through), as typed text / as a Ctrl+V of that
//                              clipboard (input::test_text: the same code as the keys). Done when the line is taken.
//   textkey enter | backspace | escape   the PC key in the open entry. Each text step logs the entry's text after it.
//   shot                       dumps the next frame (build/frame_<n>.bmp under the working folder, as MH3U_DUMP_FRAME)
//   quit                       ends the run as MH3U_EXIT_AFTER_FRAMES does (summary, caches saved)
// Lines starting with '#' are skipped; a line with an unknown step is logged and skipped whole.
//
// <file>.status (written to <file>.status.tmp, then renamed over it) is rewritten every 5 ticks and at once when a
// line is taken, its presses end or menuopen changes, "key value" lines:
//   base 0x<hex>  host address of guest address 0 in this process: a test reads guest memory with
//                 ReadProcessMemory(base + guest address); game addresses are the Cemu ones (same rpx)
//   frames <n>    swaps so far             tick <n>   the input script's clock
//   menu 0|1      the title's main menu has opened (core::g_main_menu_opened)
//   menuopen 0|1  one of the game's menus is open now (src/game/menu_mouse.cpp: lobby and NPC menus, the field menu,
//                 Yes / No prompts; not the Network Mode screens; input::menu_open)
//   done <n>      lines taken so far       busy <n>   ticks until the presses taken so far have ended (0: idle)
//   shot <n>      the frame number of the last shot's file (0: none yet)
//   text 0|1      a text entry is open (not yet confirmed / cancelled)
//   textlen <n> / textmax <n> / textrev <n>   its length and limit (UTF-16 units), its change count
//   <key> 0x<v>   addresses game code published (core/test_probe.h), e.g. startmenu (the uIDStartMenu widget)
// So a test sends a line and waits for done >= its line count and busy 0: the presses have happened.
#include "test_control.h"

#include "hle.h"

#include "dev_anchor.h"
#include "test_probe.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace mh3u::os {
namespace {

constexpr uint32_t kDefaultFrames = 4, kGap = 3, kStatusEvery = 5;

struct LivePress {
    uint32_t from, until, buttons;
    bool left = false, right = false;  // the press sets that stick
    float lx = 0, ly = 0, rx = 0, ry = 0;
};

std::string g_path;          // empty: off
uint64_t g_offset = 0;       // bytes of the file taken so far
std::string g_partial;       // a last line without its newline yet
std::vector<LivePress> g_live;
uint32_t g_done = 0, g_shot = 0, g_last_status = 0, g_busy_until = 0;
bool g_dirty = true;  // write the status at once
// "untilmenu": a button pressed every `every` ticks while no menu is open, decided each tick in here, so a press
// never lands on a menu that has just opened (a test outside reads the status a few frames late)
struct Until {
    bool active = false;
    uint32_t buttons = 0, every = 8, next = 0, left = 0, pressed = 0;
} g_until;
uint32_t g_until_result = 0;  // presses the last untilmenu made; with bit 31: it gave up (no menu)
void (*g_dump)() = nullptr;

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// "e38182" -> the bytes; false on an odd length or a non-hex digit
bool from_hex(const std::string& hex, std::string& out) {
    if (hex.size() % 2) return false;
    out.clear();
    for (size_t i = 0; i < hex.size(); i += 2) {
        char* end = nullptr;
        const std::string two = hex.substr(i, 2);
        const unsigned long b = std::strtoul(two.c_str(), &end, 16);
        if (end != two.c_str() + 2) return false;
        out += static_cast<char>(b);
    }
    return true;
}

std::vector<std::string> split_words(const std::string& s) {
    std::vector<std::string> words;
    for (size_t i = 0; i < s.size();) {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        size_t j = i;
        while (j < s.size() && !std::isspace(static_cast<unsigned char>(s[j]))) ++j;
        if (j > i) words.push_back(s.substr(i, j - i));
        i = j;
    }
    return words;
}

// button / stick names -> the press; false if a name is unknown
bool add_names(const std::string& names, LivePress& p) {
    static const struct {
        const char* n;
        uint32_t m;
    } buttons[] = {{"A", input::kA}, {"B", input::kB}, {"X", input::kX}, {"Y", input::kY}, {"L", input::kL},
                   {"R", input::kR}, {"ZL", input::kZL}, {"ZR", input::kZR}, {"PLUS", input::kPlus},
                   {"MINUS", input::kMinus}, {"UP", input::kUp}, {"DOWN", input::kDown}, {"LEFT", input::kLeft},
                   {"RIGHT", input::kRight}, {"HOME", input::kHome}};
    static const struct {
        const char* n;
        bool left;
        float x, y;
    } sticks[] = {{"LSTICK_UP", true, 0, 1},   {"LSTICK_DOWN", true, 0, -1},  {"LSTICK_LEFT", true, -1, 0},
                  {"LSTICK_RIGHT", true, 1, 0}, {"RSTICK_UP", false, 0, 1},  {"RSTICK_DOWN", false, 0, -1},
                  {"RSTICK_LEFT", false, -1, 0}, {"RSTICK_RIGHT", false, 1, 0}};
    for (size_t q = 0; q <= names.size();) {
        const size_t bar = std::min(names.find('|', q), names.size());
        const std::string n = names.substr(q, bar - q);
        q = bar + 1;
        bool found = false;
        for (const auto& b : buttons)
            if (n == b.n) p.buttons |= b.m, found = true;
        for (const auto& s : sticks)
            if (n == s.n) {
                (s.left ? p.left : p.right) = true;
                (s.left ? p.lx : p.rx) = s.x;
                (s.left ? p.ly : p.ry) = s.y;
                found = true;
            }
        if (!found) return false;
    }
    return true;
}

void run_line(const std::string& line, uint32_t now) {
    std::vector<std::vector<std::string>> steps;
    for (size_t i = 0; i <= line.size();) {
        const size_t semi = std::min(line.find(';', i), line.size());
        auto words = split_words(line.substr(i, semi - i));
        if (!words.empty()) steps.push_back(std::move(words));
        i = semi + 1;
    }
    if (steps.empty() || steps[0][0][0] == '#') return;
    ++g_done;
    g_dirty = true;
    std::vector<LivePress> presses;
    uint32_t t = g_busy_until > now ? g_busy_until + kGap : now;  // after the presses of earlier lines
    bool line_ended = false;  // untilmenu ends the line
    for (const auto& step : steps) {
      // parts joined by '&' all start at this step's t (plus an optional leading "@N"); the step ends with the last
      std::vector<std::vector<std::string>> parts;
      for (const auto& word : step) {
          if (word == "&") parts.emplace_back();
          else {
              if (parts.empty()) parts.emplace_back();
              parts.back().push_back(word);
          }
      }
      const uint32_t t0 = t;
      uint32_t t_end = t;
      const bool joint = parts.size() > 1;
      for (auto w : parts) {
        if (w.empty()) continue;
        if (joint) {
            t = t0;
            if (w[0][0] == '@') {
                t += static_cast<uint32_t>(std::strtoul(w[0].c_str() + 1, nullptr, 10));
                w.erase(w.begin());
                if (w.empty()) continue;
            }
        }
        const std::string cmd = upper(w[0]);
        const uint32_t count = w.size() > 1 ? static_cast<uint32_t>(std::strtoul(w[1].c_str(), nullptr, 10)) : 0;
        if (cmd == "WAIT") {
            t += count;
        } else if (cmd == "SHOT") {
            if (g_dump) {
                g_shot = rt().frames.load() + 2;  // gfx::dump_next_frame dumps frame (now + 2)
                g_dump();
            }
        } else if (cmd == "QUIT") {
            rt().exit_requested = true;
        } else if (cmd == "TYPE" || cmd == "PASTE" || cmd == "TEXTKEY") {
            std::string op = cmd == "TEXTKEY" ? (w.size() > 1 ? w[1] : "") : cmd, text;
            for (char& c : op) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (cmd != "TEXTKEY" && (w.size() < 2 || !from_hex(w[1], text)))
                std::printf("test control: '%s': %s <UTF-8 as hex>\n", line.c_str(), w[0].c_str());
            else if (!input::test_text(op, text))
                std::printf("test control: '%s': no text entry open (or unknown key)\n", line.c_str());
            g_dirty = true;
        } else if (cmd == "UNTILMENU") {  // untilmenu <buttons> [max presses] [every n ticks]; ends the line
            LivePress p{0, 0, 0};
            if (w.size() < 2 || !add_names(upper(w[1]), p) || !p.buttons)
                return (void)std::printf("test control: '%s': untilmenu <buttons> [max] [every]\n", line.c_str());
            g_until.active = true;
            g_until.buttons = p.buttons;
            g_until.left = w.size() > 2 ? static_cast<uint32_t>(std::strtoul(w[2].c_str(), nullptr, 10)) : 20;
            g_until.every = std::max(4u, w.size() > 3 ? static_cast<uint32_t>(std::strtoul(w[3].c_str(), nullptr, 10)) : 8u);
            g_until.next = t;
            g_until.pressed = 0;
            line_ended = true;
            break;
        } else if (cmd == "STICK" || cmd == "RSTICK") {
            if (w.size() < 3) return (void)std::printf("test control: '%s' needs x and y\n", line.c_str());
            LivePress p{t, 0, 0};
            const float x = std::strtof(w[1].c_str(), nullptr), y = std::strtof(w[2].c_str(), nullptr);
            if (cmd == "STICK") p.left = true, p.lx = x, p.ly = y;
            else p.right = true, p.rx = x, p.ry = y;
            p.until = t + (w.size() > 3 ? static_cast<uint32_t>(std::strtoul(w[3].c_str(), nullptr, 10)) : kDefaultFrames);
            presses.push_back(p);
            t = p.until + kGap;
        } else {
            LivePress p{t, t + (count ? count : kDefaultFrames), 0};
            if (!add_names(cmd, p)) return (void)std::printf("test control: unknown step '%s' in '%s'\n", w[0].c_str(), line.c_str());
            presses.push_back(p);
            t = p.until + kGap;
        }
        t_end = std::max(t_end, t);
      }
      if (joint) t = t_end;
      if (line_ended) break;
    }
    for (const LivePress& p : presses) g_busy_until = std::max(g_busy_until, p.until);
    g_live.insert(g_live.end(), presses.begin(), presses.end());
}

void poll(uint32_t now) {
    std::error_code ec;
    const uint64_t size = std::filesystem::file_size(g_path, ec);
    if (ec || size <= g_offset) return;
    FILE* f = nullptr;
    if (fopen_s(&f, g_path.c_str(), "rb") != 0 || !f) return;
    if (_fseeki64(f, static_cast<long long>(g_offset), SEEK_SET) == 0) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
            g_offset += n;
            g_partial.append(buf, n);
        }
    }
    std::fclose(f);
    for (size_t nl; (nl = g_partial.find('\n')) != std::string::npos;) {
        std::string line = g_partial.substr(0, nl);
        g_partial.erase(0, nl + 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        run_line(line, now);
    }
}

void write_status(uint32_t now) {
    const std::string tmp = g_path + ".status.tmp";
    FILE* f = nullptr;
    if (fopen_s(&f, tmp.c_str(), "wb") != 0 || !f) return;
    std::fprintf(f, "base 0x%llx\nframes %u\ntick %u\nmenu %d\nmenuopen %d\ndone %u\nbusy %u\nshot %u\nuntil 0x%x\n",
                 static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(gbase())), rt().frames.load(), now,
                 core::g_main_menu_opened.load() ? 1 : 0, input::menu_open() ? 1 : 0, g_done,
                 g_until.active ? 1u : (g_busy_until > now ? g_busy_until - now : 0), g_shot, g_until_result);
    const input::TextEntry t = input::text_state();
    std::fprintf(f, "text %d\ntextlen %zu\ntextmax %zu\ntextrev %u\n", t.active && !t.done && !t.cancelled ? 1 : 0,
                 t.text.size(), input::text_max(), t.revision);
    core::for_each_probe([f](const std::string& k, uint32_t v) { std::fprintf(f, "%s 0x%x\n", k.c_str(), v); });
    std::fclose(f);
    std::error_code ec;
    std::filesystem::rename(tmp, g_path + ".status", ec);  // replaces the old one
}

}  // namespace

void set_test_shot_hook(void (*dump_next_frame)()) { g_dump = dump_next_frame; }

void test_control_init() {
    char* v = nullptr;
    size_t len = 0;
    if (_dupenv_s(&v, &len, "MH3U_CONTROL") != 0 || !v) return;
    g_path = v;
    std::free(v);
    std::error_code ec;
    g_offset = std::filesystem::exists(g_path, ec) ? std::filesystem::file_size(g_path, ec) : 0;  // only what comes next
    std::printf("test control: %s (from byte %llu)\n", g_path.c_str(), static_cast<unsigned long long>(g_offset));
}

void test_control_apply(input::PadState& s, uint32_t frame) {
    if (g_path.empty()) return;
    poll(frame);
    if (g_until.active && frame >= g_until.next && g_live.empty()) {
        if (input::menu_open() || !g_until.left) {  // done: a menu is open, or out of presses
            g_until.active = false;
            g_until_result = g_until.pressed | (input::menu_open() ? 0u : 0x80000000u);
            g_dirty = true;
        } else {
            g_live.push_back({frame, frame + 2, g_until.buttons});
            g_busy_until = std::max(g_busy_until, frame + 2);
            --g_until.left;
            ++g_until.pressed;
            g_until.next = frame + g_until.every;
        }
    }
    const bool had_presses = !g_live.empty();
    for (size_t i = 0; i < g_live.size();) {
        const LivePress& p = g_live[i];
        if (frame >= p.until) {
            g_live.erase(g_live.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        if (frame >= p.from) {
            s.buttons |= p.buttons;
            if (p.left) s.lx = p.lx, s.ly = p.ly;
            if (p.right) s.rx = p.rx, s.ry = p.ry;
        }
        ++i;
    }
    if (had_presses && g_live.empty()) g_dirty = true;  // the last press just ended
    if (g_busy_until && frame >= g_busy_until) g_busy_until = 0;
    static bool menu_was = false;
    if (input::menu_open() != menu_was) menu_was = !menu_was, g_dirty = true;  // a menu opened / closed: tell at once
    if (g_dirty || frame - g_last_status >= kStatusEvery || frame < g_last_status) {
        g_dirty = false;
        g_last_status = frame;
        write_status(frame);
    }
}

}  // namespace mh3u::os
