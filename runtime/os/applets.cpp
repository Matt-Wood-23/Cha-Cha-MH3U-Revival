// erreula (error viewer) and swkbd (software keyboard): system applets the game loads with OSDynLoad.
//
// erreula: the error viewer's states and answers (hle_erreula_*); Cha-Cha's on-screen keyboard module draws the box and
// decides its button (error_viewer_showing / error_viewer_decide). Before 2026-12-06 it was a stub that never decided:
// a chat line the game refuses (6+ digits: error 199-0115) left free chat dead until chat mode was closed and opened.
//
// swkbd: there is no on-screen keyboard – text comes from the PC keyboard (input::begin_text: type, Backspace,
// Enter = OK, Esc = cancel; the window title shows the text). Layouts follow Cemu's swkbd (MPL-2.0, read for the
// structures): AppearArg initialText +0xC8 (UTF-16BE), maxTextLength +0xD0; KeyboardArg receiver at +0xA8;
// ReceiverArg {IEventReceiver*, u16* stringBuf, s32 stringBufSize (UTF-16 units incl. terminator), ...}; an
// IEventReceiver's vtable +0xC is its "string changed" callback (receiver, {u32 begin, u32 end}). States: 0 hidden,
// 2 displayed. The game polls SwkbdCalc every frame on its own thread: text changes are written to the receiver's
// buffer and its callback is called there.
#include "hle.h"

#include "host_input.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace mh3u::os {
namespace {

constexpr uint32_t kFormChars = 4096;  // UTF-16 units of the GetInputFormString buffer

struct Swkbd {
    bool active = false;
    uint32_t receiver = 0, buf = 0, buf_size = 0;  // SwkbdSetReceiver / AppearKeyboard
    uint32_t form = 0;                             // guest buffer returned by SwkbdGetInputFormString
    uint32_t param = 0;                            // guest {begin, end} for the change callback
    uint32_t pushed = 0;                           // text revision last written to the receiver
    int font_work = 0, predict_work = 0;           // pending "sub-thread" calls after create (as in Cemu)
    uint32_t max = 0;                              // the entry's limit (to open it again)
    uint32_t calcs = 0;                            // SwkbdCalc calls (the game's frames while the keyboard is used)
    bool ok_told = false;                          // this entry's OK was reported to the game
    uint32_t ok_calc = 0;                          // ... when calcs was this
} g_kbd;
// After OK the game checks the text and closes the form (the same frame, measured on chat). When it refuses the text
// instead - an error while the form is still open (MH3U chat: a line with 6+ digits -> error 199-0115), or the form
// still open kReopenCalcs frames after the OK - the entry opens again with the same text to be edited, as the console's
// keyboard stays up. (Left done, OK stayed pressed: each time the error closed the game checked the same text again,
// and showed the error again, until chat mode was closed.)
constexpr uint32_t kReopenCalcs = 30;
void reopen_refused(const char* why) {  // the entry, done, opens again with its text
    g_kbd.ok_told = false;
    input::begin_text(input::text_state().text, g_kbd.max);
    std::printf("swkbd: text refused (%s): entry open again\n", why);
}

std::u16string read_u16(const uint8_t* base, uint32_t a, size_t max) {
    std::u16string s;
    if (!a) return s;
    for (size_t i = 0; !max || i < max; ++i) {
        const char16_t c = static_cast<char16_t>(ppc::ld16(base, a + static_cast<uint32_t>(2 * i)));
        if (!c) break;
        s += c;
    }
    return s;
}

void write_u16(uint8_t* base, uint32_t a, const std::u16string& s, size_t cap) {
    const size_t n = std::min(s.size(), cap ? cap - 1 : 0);
    for (size_t i = 0; i < n; ++i) ppc::st16(base, a + static_cast<uint32_t>(2 * i), s[i]);
    if (cap) ppc::st16(base, a + static_cast<uint32_t>(2 * n), 0);
}

std::string to_utf8(const std::u16string& s) {
    std::string out;
    for (char16_t c : s) {
        const uint32_t u = c;
        if (u < 0x80) out += static_cast<char>(u);
        else if (u < 0x800) out += {static_cast<char>(0xC0 | (u >> 6)), static_cast<char>(0x80 | (u & 0x3F))};
        else out += {static_cast<char>(0xE0 | (u >> 12)), static_cast<char>(0x80 | ((u >> 6) & 0x3F)), static_cast<char>(0x80 | (u & 0x3F))};
    }
    return out;
}

// The error viewer. The game shows a system error (an error code, or its own text with one or two buttons) and waits
// until a button is decided, then closes it. States as Cemu's erreula (MPL-2.0, read for the layout and states):
// 0 hidden, 1 appearing, 2 visible, 3 disappearing; appearing and disappearing pass by themselves after a short fade.
// Cha-Cha draws the box itself (src/game/soft_keyboard.cpp, through error_viewer_showing / error_viewer_decide).
// AppearArg: errorType +0x00 (0 code, 1 text, 2 text + one button, 3 text + two buttons), renderTarget +0x04,
// controllerType +0x08, errorCode +0x10 (e.g. 1990115 = 199-0115), UTF-16BE text +0x18, button 1 +0x1C,
// button 2 +0x20, title +0x24.
struct ErrorViewer {
    std::mutex m;
    uint32_t state = 0;
    std::chrono::steady_clock::time_point since{};
    int32_t selection = -1;  // -1 none yet, 0 the first (or only) button, 1 the second
    uint32_t type = 0, code = 0;
    std::u16string text, button1, button2, title;
} g_err;
constexpr auto kErrFade = std::chrono::milliseconds(80);

void err_set(uint32_t state) {
    g_err.state = state;
    g_err.since = std::chrono::steady_clock::now();
}
void err_advance() {  // with g_err.m held
    if ((g_err.state == 1 || g_err.state == 3) && std::chrono::steady_clock::now() - g_err.since >= kErrFade)
        err_set(g_err.state == 1 ? 2 : 0);
}

void hle_erreula_appear_error(ppc::Context& ctx, uint8_t* base) {
    const uint32_t a = arg(ctx, 0);
    std::lock_guard g(g_err.m);
    g_err.type = ppc::ld32(base, a);
    g_err.code = ppc::ld32(base, a + 0x10);
    g_err.text = read_u16(base, ppc::ld32(base, a + 0x18), 1024);
    g_err.button1 = read_u16(base, ppc::ld32(base, a + 0x1C), 64);
    g_err.button2 = read_u16(base, ppc::ld32(base, a + 0x20), 64);
    g_err.title = read_u16(base, ppc::ld32(base, a + 0x24), 128);
    g_err.selection = -1;
    err_set(1);
    std::printf("erreula: error %03u-%04u shown (type %u)%s%s\n", g_err.code / 10000, g_err.code % 10000, g_err.type,
                g_err.text.empty() ? "" : ": ", to_utf8(g_err.text).c_str());
    if (g_kbd.active && input::text_state().done) reopen_refused("an error over the keyboard");
}
void hle_erreula_disappear_error(ppc::Context&, uint8_t*) {
    std::lock_guard g(g_err.m);
    err_advance();
    if (g_err.state == 1 || g_err.state == 2) err_set(3);
}
void hle_erreula_calc(ppc::Context&, uint8_t*) {
    std::lock_guard g(g_err.m);
    err_advance();
}
void hle_erreula_get_state(ppc::Context& ctx, uint8_t*) {
    std::lock_guard g(g_err.m);
    err_advance();
    ret(ctx, g_err.state);
}
// Which button was decided. A one-button box (an error code, or text with OK) answers as its right button: MH3U goes on
// after an error on the right one and shows the error again on the left one (traced 2026-12-06: left -> error 199-0115
// again 7 frames later); Cemu's erreula answers the same way (its left / right checks are the other way round, so OK,
// which it records as left, reads as right). Two buttons: left is the first, right the second.
bool err_left() { return g_err.selection >= 0 && g_err.type == 3 && g_err.selection == 0; }
bool err_right() { return g_err.selection >= 0 && (g_err.type != 3 || g_err.selection == 1); }
void hle_erreula_is_decided(ppc::Context& ctx, uint8_t*) {
    std::lock_guard g(g_err.m);
    ret(ctx, g_err.selection >= 0 ? 1 : 0);
}
void hle_erreula_is_decided_left(ppc::Context& ctx, uint8_t*) {
    std::lock_guard g(g_err.m);
    ret(ctx, err_left() ? 1 : 0);
}
void hle_erreula_is_decided_right(ppc::Context& ctx, uint8_t*) {
    std::lock_guard g(g_err.m);
    ret(ctx, err_right() ? 1 : 0);
}
void hle_erreula_result_code(ppc::Context& ctx, uint8_t*) {  // -1 before a button is decided; then 0 (one button) or 0 / 1
    std::lock_guard g(g_err.m);
    const uint32_t code = g_err.selection < 0 ? 0xFFFFFFFFu : g_err.type == 3 ? static_cast<uint32_t>(g_err.selection) : 0;
    ret(ctx, code);
}
void hle_erreula_result_type(ppc::Context& ctx, uint8_t*) {  // 0 none yet, 1 finish
    std::lock_guard g(g_err.m);
    ret(ctx, g_err.selection >= 0 ? 1 : 0);
}
void hle_erreula_destroy(ppc::Context&, uint8_t*) {
    std::lock_guard g(g_err.m);
    g_err.state = 0;
    g_err.selection = -1;
}

#define SWKBD(name, sym) static void hle_swkbd_##name([[maybe_unused]] ppc::Context& ctx, [[maybe_unused]] uint8_t* base)

// BOOL SwkbdCreate(u8* work, RegionType, u32, FSClient*). Takes about a second, as the real one loading its
// resources: Cemu found MH3U soft-locks if it returns at once.
SWKBD(Create, ) {
    std::printf("swkbd: created\n");
    std::this_thread::sleep_for(std::chrono::seconds(1));
    g_kbd.font_work = g_kbd.predict_work = 3;  // the game's sub-thread polls these before using the keyboard
    if (!g_kbd.form) {
        g_kbd.form = rt().mem->alloc_hle(kFormChars * 2, 4);
        g_kbd.param = rt().mem->alloc_hle(8, 4);
    }
    ret(ctx, 1);
}
SWKBD(Destroy, ) {
    input::end_text();
    g_kbd.active = false;
    ret(ctx, 0);
}
// BOOL SwkbdAppearInputForm(const AppearArg&)
SWKBD(AppearInputForm, ) {
    const uint32_t a = arg(ctx, 0);
    uint32_t max = ppc::ld32(base, a + 0xD0);
    if (!max || max >= kFormChars) max = kFormChars - 1;
    input::begin_text(read_u16(base, ppc::ld32(base, a + 0xC8), max), max);
    std::printf("swkbd: input form opened (max %u characters)\n", max);
    g_kbd.active = true;
    g_kbd.pushed = 0;
    g_kbd.max = max;
    g_kbd.ok_told = false;
    ret(ctx, 1);
}
// BOOL SwkbdAppearKeyboard(const KeyboardArg&): keyboard only, text goes to the receiver
SWKBD(AppearKeyboard, ) {
    const uint32_t r = arg(ctx, 0) + 0xA8;
    g_kbd.receiver = ppc::ld32(base, r);
    g_kbd.buf = ppc::ld32(base, r + 4);
    g_kbd.buf_size = ppc::ld32(base, r + 8);
    input::begin_text(u"", g_kbd.buf_size > 1 ? g_kbd.buf_size - 1 : 0);
    std::printf("swkbd: keyboard opened (buffer %u characters)\n", g_kbd.buf_size);
    g_kbd.active = true;
    g_kbd.pushed = 0;
    g_kbd.max = g_kbd.buf_size > 1 ? g_kbd.buf_size - 1 : 0;
    g_kbd.ok_told = false;
    ret(ctx, 1);
}
SWKBD(DisappearInputForm, ) {
    input::end_text();
    g_kbd.active = false;
    ret(ctx, 1);
}
SWKBD(DisappearKeyboard, ) {
    input::end_text();
    g_kbd.active = false;
    ret(ctx, 1);
}
// BOOL SwkbdSetReceiver(const ReceiverArg&)
SWKBD(SetReceiver, ) {
    const uint32_t r = arg(ctx, 0);
    g_kbd.receiver = ppc::ld32(base, r);
    g_kbd.buf = ppc::ld32(base, r + 4);
    g_kbd.buf_size = ppc::ld32(base, r + 8);
    ret(ctx, 0);
}
// void SwkbdCalc(const ControllerInfo&): per frame on the game's thread – push typed text to the receiver
SWKBD(Calc, ) {
    if (!g_kbd.active) return;
    ++g_kbd.calcs;
    if (g_kbd.ok_told && g_kbd.calcs - g_kbd.ok_calc >= kReopenCalcs && input::text_state().done)
        reopen_refused("the form kept open after OK");
    const input::TextEntry t = input::text_state();
    if (t.revision == g_kbd.pushed) return;
    g_kbd.pushed = t.revision;
    if (!g_kbd.buf || g_kbd.buf_size < 1) return;
    write_u16(base, g_kbd.buf, t.text, g_kbd.buf_size);
    if (!g_kbd.receiver) return;
    const uint32_t vtable = ppc::ld32(base, g_kbd.receiver);
    const uint32_t changed = vtable ? ppc::ld32(base, vtable + 0xC) : 0;
    if (!changed) return;
    ppc::st32(base, g_kbd.param, 0);
    ppc::st32(base, g_kbd.param + 4, 0);
    ppc::Context c = ctx;
    c.r[3] = g_kbd.receiver;
    c.r[4] = g_kbd.param;
    ppc::call_indirect(c, base, changed);
}
SWKBD(GetStateInputForm, ) { ret(ctx, g_kbd.active ? 2 : 0); }
SWKBD(GetStateKeyboard, ) { ret(ctx, g_kbd.active ? 2 : 0); }
// BOOL SwkbdIsDecideOkButton(bool*) / SwkbdIsDecideCancelButton(bool*)
SWKBD(IsDecideOkButton, ) {
    const bool done = g_kbd.active && input::text_state().done;
    if (done && !g_kbd.ok_told) g_kbd.ok_told = true, g_kbd.ok_calc = g_kbd.calcs;
    ret(ctx, done ? 1 : 0);
}
SWKBD(IsDecideCancelButton, ) { ret(ctx, g_kbd.active && input::text_state().cancelled ? 1 : 0); }
// const char16_t* SwkbdGetInputFormString()
SWKBD(GetInputFormString, ) {
    write_u16(base, g_kbd.form, input::text_state().text, kFormChars);
    ret(ctx, g_kbd.form);
}
// BOOL SwkbdIsNeedCalcSubThreadFont() / ...Predict(); void SwkbdCalcSubThreadFont() / ...Predict(): a little
// pretend work after create, each step ~5 ms
SWKBD(IsNeedCalcSubThreadFont, ) { ret(ctx, g_kbd.font_work > 0 ? 1 : 0); }
SWKBD(IsNeedCalcSubThreadPredict, ) { ret(ctx, g_kbd.predict_work > 0 ? 1 : 0); }
SWKBD(CalcSubThreadFont, ) {
    if (g_kbd.font_work <= 0) return;
    --g_kbd.font_work;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
}
SWKBD(CalcSubThreadPredict, ) {
    if (g_kbd.predict_work <= 0) return;
    --g_kbd.predict_work;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
}
// BOOL SwkbdInitLearnDic(void* dic): an empty learning dictionary (0xA460 bytes, "NJDC" header and trailer; field
// values as Cemu documents them). The game needs this to succeed before it opens the keyboard.
SWKBD(InitLearnDic, ) {
    const uint32_t d = arg(ctx, 0);
    if (!d || !g_kbd.form) {
        ret(ctx, 0);
        return;
    }
    constexpr uint32_t kSize = 0xA460, kEntries = 1000, kStride = 0x20, kMagic = 0x4E4A4443;  // "NJDC"
    const uint32_t first = 0x48, second = first + (kEntries + 1) * 2, index_end = second + (kEntries + 1) * 2;
    std::memset(base + d, 0, kSize);
    const uint32_t fields[][2] = {{0x00, kMagic},      {0x04, 0x30000},    {0x08, 0x80020000}, {0x0C, kSize - 0x48},
                                  {0x10, 0x2C},        {0x14, 0x6E},       {0x18, 0x6E},       {0x1C, index_end},
                                  {0x28, kEntries},    {0x2C, kStride},    {0x3C, first},      {0x40, second},
                                  {0x44, index_end + kEntries * kStride}, {kSize - 4, kMagic}};
    for (const auto& f : fields) ppc::st32(base, d + f[0], f[1]);
    ret(ctx, 1);
}
// void SwkbdGetDrawStringInfo(DrawStringInfo*): no drawn string (all -1, as in Cemu)
SWKBD(GetDrawStringInfo, ) {
    const uint32_t p = arg(ctx, 0);
    for (uint32_t i = 0; i < 6; ++i) ppc::st32(base, p + 4 * i, 0xFFFFFFFFu);
    base[p + 0x18] = 0;
}

}  // namespace

bool error_viewer_showing(uint32_t& code, std::u16string& text, std::u16string& button1, std::u16string& button2) {
    std::lock_guard g(g_err.m);
    err_advance();
    if ((g_err.state != 1 && g_err.state != 2) || g_err.selection >= 0) return false;
    code = g_err.code;
    text = g_err.type == 0 ? std::u16string() : g_err.text;  // type 0: the code alone (the system has the words)
    button1 = g_err.type >= 2 ? g_err.button1 : std::u16string();
    button2 = g_err.type == 3 ? g_err.button2 : std::u16string();
    return true;
}

void error_viewer_decide(int button) {
    std::lock_guard g(g_err.m);
    err_advance();
    if ((g_err.state != 1 && g_err.state != 2) || g_err.selection >= 0) return;
    g_err.selection = button == 1 && g_err.type == 3 ? 1 : 0;
    std::printf("erreula: error %03u-%04u answered (button %d)\n", g_err.code / 10000, g_err.code % 10000, g_err.selection);
}

void register_applets(Runtime&) {
    const char* erreula_created[] = {
        "erreula.ErrEulaCreate__3RplFPUcQ3_2nn7erreula10RegionTypeQ3_2nn7erreula8LangTypeP8FSClient",
    };
#define E(fn, sym) ppc::register_import("erreula." sym, &fn);
    E(hle_erreula_appear_error, "ErrEulaAppearError__3RplFRCQ3_2nn7erreula9AppearArg")
    E(hle_erreula_disappear_error, "ErrEulaDisappearError__3RplFv")
    E(hle_erreula_calc, "ErrEulaCalc__3RplFRCQ3_2nn7erreula14ControllerInfo")
    E(hle_erreula_get_state, "ErrEulaGetStateErrorViewer__3RplFv")
    E(hle_erreula_is_decided, "ErrEulaIsDecideSelectButtonError__3RplFv")
    E(hle_erreula_is_decided_left, "ErrEulaIsDecideSelectLeftButtonError__3RplFv")
    E(hle_erreula_is_decided_right, "ErrEulaIsDecideSelectRightButtonError__3RplFv")
    E(hle_erreula_result_code, "ErrEulaGetResultCode__3RplFv")
    E(hle_erreula_result_type, "ErrEulaGetResultType__3RplFv")
    E(hle_erreula_destroy, "ErrEulaDestroy__3RplFv")
#undef E
    const char* idle[] = {
        "erreula.ErrEulaAppearHomeNixSign__3RplFRCQ3_2nn7erreula14HomeNixSignArg",
        "erreula.ErrEulaChangeLang__3RplFQ3_2nn7erreula8LangType",
        "erreula.ErrEulaDisappearHomeNixSign__3RplFv",
        "erreula.ErrEulaDrawDRC__3RplFv",
        "erreula.ErrEulaDrawTV__3RplFv",
        "erreula.ErrEulaGetSelectButtonNumError__3RplFv",
        "erreula.ErrEulaIsAppearHomeNixSign__3RplFv",
        "erreula.ErrEulaIsSelectCursorActive__3RplFv",
        "erreula.ErrEulaSetControllerRemo__3RplFQ3_2nn7erreula14ControllerType",
        // swkbd calls with nothing to do: no on-screen keyboard is drawn or navigated
        "swkbd.SwkbdConfirmUnfixAll__3RplFv",
        "swkbd.SwkbdDrawDRC__3RplFv",
        "swkbd.SwkbdDrawTV__3RplFv",
        "swkbd.SwkbdGetKeyboardCondition__3RplFPQ3_2nn5swkbd17KeyboardCondition",
        "swkbd.SwkbdInactivateSelectCursor__3RplFv",
        "swkbd.SwkbdIsCoveredWithSubWindow__3RplFv",
        "swkbd.SwkbdIsKeyboardTarget__3RplFPQ3_2nn5swkbd14IEventReceiver",
        "swkbd.SwkbdIsSelectCursorActive__3RplFv",
        "swkbd.SwkbdSetControllerRemo__3RplFQ3_2nn5swkbd14ControllerType",
        "swkbd.SwkbdSetCursorPos__3RplFi",
        "swkbd.SwkbdSetEnableOkButton__3RplFb",
        "swkbd.SwkbdSetSelectFrom__3RplFi",
        "swkbd.SwkbdSetUserControllerEventObj__3RplFPQ3_2nn5swkbd19IControllerEventObj",
        "swkbd.SwkbdSetUserSoundObj__3RplFPQ3_2nn5swkbd9ISoundObj",
    };
    for (const char* n : erreula_created) ppc::register_import(n, [](ppc::Context& c, uint8_t*) { ret(c, 1); });
    for (const char* n : idle) ppc::register_import(n, [](ppc::Context& c, uint8_t*) { ret(c, 0); });
#define R(name, sym) ppc::register_import("swkbd." sym, &hle_swkbd_##name);
    R(Create, "SwkbdCreate__3RplFPUcQ3_2nn5swkbd10RegionTypeUiP8FSClient")
    R(Destroy, "SwkbdDestroy__3RplFv")
    R(AppearInputForm, "SwkbdAppearInputForm__3RplFRCQ3_2nn5swkbd9AppearArg")
    R(AppearKeyboard, "SwkbdAppearKeyboard__3RplFRCQ3_2nn5swkbd11KeyboardArg")
    R(DisappearInputForm, "SwkbdDisappearInputForm__3RplFv")
    R(DisappearKeyboard, "SwkbdDisappearKeyboard__3RplFv")
    R(SetReceiver, "SwkbdSetReceiver__3RplFRCQ3_2nn5swkbd11ReceiverArg")
    R(Calc, "SwkbdCalc__3RplFRCQ3_2nn5swkbd14ControllerInfo")
    R(GetStateInputForm, "SwkbdGetStateInputForm__3RplFv")
    R(GetStateKeyboard, "SwkbdGetStateKeyboard__3RplFv")
    R(IsDecideOkButton, "SwkbdIsDecideOkButton__3RplFPb")
    R(IsDecideCancelButton, "SwkbdIsDecideCancelButton__3RplFPb")
    R(GetInputFormString, "SwkbdGetInputFormString__3RplFv")
    R(GetDrawStringInfo, "SwkbdGetDrawStringInfo__3RplFPQ3_2nn5swkbd14DrawStringInfo")
    R(IsNeedCalcSubThreadFont, "SwkbdIsNeedCalcSubThreadFont__3RplFv")
    R(IsNeedCalcSubThreadPredict, "SwkbdIsNeedCalcSubThreadPredict__3RplFv")
    R(CalcSubThreadFont, "SwkbdCalcSubThreadFont__3RplFv")
    R(CalcSubThreadPredict, "SwkbdCalcSubThreadPredict__3RplFv")
    R(InitLearnDic, "SwkbdInitLearnDic__3RplFPv")
#undef R
}

}  // namespace mh3u::os
