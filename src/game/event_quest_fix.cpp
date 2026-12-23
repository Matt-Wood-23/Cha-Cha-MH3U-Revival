// Event quests hosted by a Japanese player, readable on this (US) game. Without it the guest crashed on load-in: a
// Western quest record stores each text field as five strings (eng fre ger ita spa), a Japanese one as one, so the
// reader took the JP record's data as strings, the quest was lost, the lookup by its number returned null and
// FUN_02178EE0 crashed at 0x02178F3C. Port of the US group of the Cemu pack MH3U_EventQuestFix (patch_eventquest.asm,
// mh3u_server/graphic_packs), which was tested with JP v96 hosts and US / EU guests on 2026-11-23.
//
// Replaces:
//   FUN_02076B6C questReadStrings? (r3 = the rQuestData, r4 = its five string slots, r5 = the reader): for each
//   language a u32 length (reader vtable [reader+0x14] +0x1C), a block of length + 1 from the game heap
//   ([0x103D612C] vtable +0x3C, align 0x10) and the bytes (FUN_02D93F10). rQuestData::vf10 (the record reader) calls
//   it for its six text fields: 0x02076D70 (name), 0x02076D8C, DB4, DD0, E04, E14 (objective, sub objective,
//   failure, client, description). Other callers get the original.
//   thunk 0x02059C44 -> FUN_02059A5C (a quest board summary from wire order), called from FUN_0224E3E8 at 0x0224E920
//   with r3 = the 0x92E-byte summary a host sends, its quest number at r3 - 4. Other callers get the original.
// Status: wip - a port of the tested pack; not yet seen with a Japanese host on Cha-Cha.
//
// The record: after the name's first string, the next u32 tells the layouts apart. On a Western record it is the
// second string's length (high half 0); on a JP record it is the u16 quest number and the start of the objective's
// length (high half = that length's low bytes, not 0 unless the objective is empty). A JP record's one string per
// field is read and copied into all five slots (each slot is freed on its own, so each gets its own block), then
// replaced by the Western text for that quest number (the game's own us / eu quest files, or our English text for
// the nine JP quests whose Western copies are DUMMY placeholders), or else converted from Shift-JIS to UTF-8: kana
// and full-width ASCII are kept, the Western font has no kanji, so each of those becomes '*'.
//
// The board summary: a JP host sends one name (0x1E bytes) + one objective (0x3E) where this game expects five + five
// (name slots at +0, the quest number at +0x96, objective slots at +0x98, six u16 at +0x1CE). It is told apart by
// where the quest number is, rewritten into the Western layout and given the same text as the record, the table's
// five strings going to the summary's slots in the game's language order (eng fre spa ger ita).
//
// The JP build (MH3U_JP) has the other direction, the pack's JP group: Western records and summaries readable on the
// JP game, and the revival's event quests loaded at boot (the JP game never reads the save's quest packs):
//   0x02D93868 the stream read (r3 reader, r4 dest, r5 length); rQuestData::vf10 (0x02076B10) reads each text field
//   with one call (returns 0x02076BCC name, C58, CF4, D84, E2C, EB0). After the name, the u16 at +2 of the buffered
//   data is 0 on a Western record (the next string's u32 length) and a text length on a JP one ([u16 number][u32
//   length]); on a Western record the other four strings of each field are read and dropped (English kept).
//   0x02059CD4 the board summary from wire order, from 0x0224EB84: a Western summary (number at +0x96, not +0x1E) is
//   rewritten into the JP layout (one name, the first objective, the six u16 moved).
//   0x02D637A8 a heap getter; FUN_02165630 (the quest table) calls it at 0x021657D8 right after its loop
//   over quest\quest has filled the table (this+0x48) and the count (0x10314A40), every time it builds the table (at
//   the save load and again after a quest: the game frees it in between). There the list quest\revival and its
//   q_NNNNN quests are loaded too, loose files (<data>/mods/content/nativeCafe/quest/revival.list and q_NNNNN.quest,
//   JP layout, written by the launcher) into a bigger table, before the code after the call reads the count.
//
// MH3U_EVENT_QUEST_FIX=0 turns it off; MH3U_EVENT_QUEST_FIX_LOG=1 logs each JP record and summary (JP build: each
// Western record and summary, and the revival quests).
#include "event_quest_fix.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "functions.h"
#include "originals.h"

namespace mh3u::game {
namespace {

EventQuestFiles g_files;
bool g_log = false;

#if !MH3U_JP  // the US / EU game: Japanese records and summaries

constexpr size_t kFields = 6, kLangs = 5;
constexpr uint32_t kHeap = 0x103D612C;
constexpr uint32_t kNameSite = 0x02076D70;
constexpr std::array<uint32_t, 5> kMoreSites = {0x02076D8C, 0x02076DB4, 0x02076DD0, 0x02076E04, 0x02076E14};
constexpr uint32_t kBoardCall = 0x0224E924;  // return address of the summary conversion (bl at 0x0224E920)
constexpr size_t kNameMax = 0x1D, kObjectiveMax = 0x3D;  // the board's slots (0x1E / 0x3E with the NUL)
constexpr std::array<uint32_t, kLangs> kBoardSlot = {0, 1, 3, 4, 2};  // file language k -> the summary's slot

// Our English text for the nine JP quests whose Western copies are DUMMY placeholders (fields: name, objective,
// sub objective, failure, client, description; one text for all five languages). 20101 reuses the official 20151
// quest's text, the other eight are translations from the Japanese files (approved for English 2026-11-23). Same
// table as the launcher's eventfix_names.JP_NAMES.
const std::map<uint32_t, std::array<const char*, kFields>> kJpNames = {
    {20101, {"Sgt. Frog: Recon Mission",
            "Hunt a Gobul",
            "",
            "Reward hits 0, or time\r\nexpires.",
            "Keronians in Hiding",
            "Reports say a powerful military\r\nforce is hidden in the seas around\r\nthis island to counter our invasion!\r\nI must assess its strength at once,\r\nbut I'm tied up with daily duties.\r\nI'm counting on you!"}},
    {20204, {"JUMP: Twin Red Menaces",
            "Hunt 2 Volvidons",
            "",
            "Reward hits 0, or time\r\nexpires.",
            "One-Eyed Blackbeard",
            "Two red objects fell on the\r\nSandy Plains. The men I sent to\r\ninvestigate never came back, so\r\nthat's where you come in. Your\r\nreward? A ticket to becoming a\r\nreal pirate. It's a rare one!"}},
    {20206, {"YAIBA: Wind and Thunder Gods",
            "Hunt a Sand Barioth\r\nand a Zinogre",
            "",
            "Reward hits 0, or time\r\nexpires.",
            "Sharp-Eyed Little Old Man",
            "I came to slay the fearsome wind\r\nand thunder wyverns, but my back\r\nchose this moment to give out!\r\nBe a dear and beat them for me.\r\nDo it and I'll hand over my\r\nsecret scroll of techniques."}},
    {20207, {"Baki: The Demon's Genes",
            "Hunt a Zinogre",
            "",
            "Reward hits 0, or time\r\nexpires.",
            "13th Head of the Tokugawa",
            "Any born a hunter dreams of\r\nbeing the strongest on Earth!\r\nCome, mighty one! Grapple bare\r\nand show me your true strength!\r\nTo the victor, I shall grant\r\nthe Proof of a true warrior!"}},
    {20208, {"Armed Front: A Man's Duel!",
            "Hunt 2 Barroth",
            "",
            "Reward hits 0, or time\r\nexpires.",
            "Armed Front's 7th Leader",
            "Hunt two brawler monsters. This\r\njob won't be easy, but pull it\r\noff and I'll call you a real man.\r\nLet's see if you've got what it\r\ntakes to wear our skull crest."}},
    {20301, {"JUMP: Agnaktor Onslaught!!",
            "Hunt 2 Agnaktor",
            "",
            "Reward hits 0, or time\r\nexpires.",
            "One-Eyed Blackbeard",
            "A tough job for the hunters\r\namong hunters. With effort,\r\nfriendship and victory as your\r\nweapons, hunt two Agnaktor! Win\r\nand I'll give you a special\r\nticket for the great sword of a\r\nlegendary one-eyed pirate!"}},
    {20304, {"USJ: Plesioth 3D",
            "Hunt a Plesioth",
            "",
            "Reward hits 0, or time\r\nexpires.",
            "Swordsman in Silver Sol",
            "USJ presents its hottest, most\r\nexciting attraction: Plesioth\r\nAdventure! A colossal body\r\nbearing down! Thrills that leap\r\nright out at you! Come join\r\nthis grand adventure!"}},
    {20305, {"USJ: Azure Rathalos Hunt",
            "Hunt 2 Azure Rathalos",
            "",
            "Reward hits 0, or time\r\nexpires.",
            "Swordsman in Silver Sol",
            "USJ presents its coolest, most\r\nfantastic attraction: the Azure\r\nRathalos Show! \"Azure\" is a\r\nforeign word for blue. Even\r\nhunting has gone international!"}},
    {20308, {"Attack on Titan: Cadet Drill",
            "Slay a Hallowed Jhen Mohran\r\nor repel it",
            "",
            "Reward or Dragonship Integrity\r\nhits 0, or time expires.",
            "Girl with a Big Appetite",
            "I'd love to see how your soldiers\r\n...I mean hunters, take down a\r\nbeast this size without vertical\r\nmaneuver gear. As thanks, I'll\r\ngive you materials for the\r\nspecial blades our soldiers use."}},
};

using Fields = std::array<std::array<std::string, kLangs>, kFields>;

std::once_flag g_names_once;
std::map<uint32_t, Fields> g_names;

struct Record {
    uint32_t reader = 0, quest = 0, field = 0;
    bool jp = false;
} g_record;

// ---- the Western names: the game's own quest files, then kJpNames for the numbers they lack ----------------------

// UTF-8 cut to at most `limit` bytes without splitting a character
std::string clip(std::string s, size_t limit) {
    if (s.size() <= limit) return s;
    s.resize(limit);
    while (!s.empty() && (static_cast<uint8_t>(s.back()) & 0xC0) == 0x80) s.pop_back();
    if (!s.empty() && static_cast<uint8_t>(s.back()) >= 0xC0) s.pop_back();
    return s;
}

uint32_t le32(const std::vector<uint8_t>& d, size_t p) { return d[p] | d[p + 1] << 8 | d[p + 2] << 16 | uint32_t{d[p + 3]} << 24; }

// (quest number, six fields of five strings) of a Western record (q_NNNNN.quest), false if it isn't one
bool walk(const std::vector<uint8_t>& d, uint32_t& no, Fields& out) {
    size_t pos = 8, field = 0;
    auto strings = [&]() {
        for (size_t lang = 0; lang < kLangs; ++lang) {
            if (pos + 4 > d.size()) return false;
            const uint32_t n = le32(d, pos);
            if (n > 0x1800 || pos + 4 + n > d.size()) return false;
            out[field][lang].assign(reinterpret_cast<const char*>(d.data() + pos + 4), n);
            pos += 4 + n;
        }
        ++field;
        return true;
    };
    auto skip = [&](size_t n) { pos += n; return pos <= d.size(); };
    if (!strings() || pos + 2 > d.size()) return false;
    no = d[pos] | d[pos + 1] << 8;
    return skip(2) && strings() && skip(2) && strings() && skip(2) && strings() && skip(6) && strings() && strings();
}

void load_names() {
    if (g_files.list && g_files.read)
        for (const char* sub : {"eu", "us"}) {
            const std::string dir = std::string("/vol/content/nativeCafe/quest/") + sub;
            for (const std::string& name : g_files.list(dir)) {
                unsigned n = 0;
                if (!name.ends_with(".quest") || sscanf_s(name.c_str(), "q_%u", &n) != 1) continue;
                if (!((n >= 20000 && n < 30000) || (n >= 60000 && n < 70000)) || g_names.count(n)) continue;
                const std::vector<uint8_t> d = g_files.read(dir + "/" + name);
                uint32_t no = 0;
                Fields f;
                if (d.empty() || !walk(d, no, f) || no != n || f[0][0].empty()) continue;
                std::string head = f[0][0].substr(0, 5);
                std::transform(head.begin(), head.end(), head.begin(), [](char c) { return static_cast<char>(std::toupper(static_cast<uint8_t>(c))); });
                if (head == "DUMMY") continue;
                g_names[n] = f;
            }
        }
    const size_t from_files = g_names.size();
    for (const auto& [n, texts] : kJpNames)
        if (!g_names.count(n)) {
            Fields f;
            for (size_t i = 0; i < kFields; ++i) f[i].fill(texts[i]);
            g_names[n] = f;
        }
    for (auto& [n, f] : g_names)
        for (size_t lang = 0; lang < kLangs; ++lang) {
            f[0][lang] = clip(f[0][lang], kNameMax);
            f[1][lang] = clip(f[1][lang], kObjectiveMax);
        }
    std::printf("event quest fix: Western names for %zu quests (%zu from the game's quest files)\n", g_names.size(), from_files);
}

const Fields* names_for(uint32_t quest) {
    std::call_once(g_names_once, load_names);
    auto it = g_names.find(quest);
    return it == g_names.end() ? nullptr : &it->second;
}

// ---- Shift-JIS -> UTF-8 (what the Western font can draw) ---------------------------------------------------------

// 0x81 xx punctuation kept as ASCII
constexpr uint8_t kPunct[][2] = {{0x40, 0x20}, {0x41, 0x2C}, {0x42, 0x2E}, {0x43, 0x2C}, {0x44, 0x2E}, {0x46, 0x3A},
                                 {0x47, 0x3B}, {0x48, 0x3F}, {0x49, 0x21}, {0x5E, 0x2F}, {0x69, 0x28}, {0x6A, 0x29},
                                 {0x75, 0x22}, {0x76, 0x22}, {0x7B, 0x2B}, {0x7C, 0x2D}, {0x81, 0x3D}, {0x93, 0x25}};

// at most `cap` bytes (no NUL), never splitting a character - the pack's converter, byte for byte
std::string sjis_to_utf8(const uint8_t* in, size_t cap) {
    std::string out;
    auto one = [&](uint32_t c) { if (out.size() + 1 > cap) return false; out += static_cast<char>(c); return true; };
    auto three = [&](uint32_t c) {
        if (out.size() + 3 > cap) return false;
        out += static_cast<char>(0xE0 | c >> 12);
        out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (c & 0x3F));
        return true;
    };
    for (size_t i = 0; in[i];) {
        const uint32_t a = in[i++];
        if (a < 0x80) {
            if (!one(a)) break;
            continue;
        }
        if (a < 0x81 || (a > 0x9F && a < 0xE0) || a > 0xFC || !in[i]) {
            if (!one('*')) break;
            continue;
        }
        const uint32_t b = in[i++];
        uint32_t ascii = '*', wide = 0;
        if (a == 0x81) {
            if (b == 0x45) wide = 0x30FB;       // katakana middle dot
            else if (b == 0x5B) wide = 0x30FC;  // long vowel mark
            else
                for (const auto& p : kPunct)
                    if (p[0] == b) ascii = p[1];
        } else if (a == 0x82) {
            if (b >= 0x4F && b - 0x4F <= 9) ascii = '0' + (b - 0x4F);
            else if (b >= 0x60 && b - 0x60 <= 25) ascii = 'A' + (b - 0x60);
            else if (b >= 0x81 && b - 0x81 <= 25) ascii = 'a' + (b - 0x81);
            else if (b >= 0x9F && b - 0x9F <= 0x52) wide = 0x3041 + (b - 0x9F);  // hiragana
        } else if (a == 0x83) {
            if (b >= 0x40 && b - 0x40 <= 0x3E) wide = 0x30A1 + (b - 0x40);  // katakana
            else if (b >= 0x80 && b - 0x80 <= 0x16) wide = 0x30E0 + (b - 0x80);
        }
        if (!(wide ? three(wide) : one(ascii))) break;
    }
    return out;
}

// ---- guest calls -------------------------------------------------------------------------------------------------

uint32_t heap_alloc(ppc::Context& ctx, uint8_t* base, uint32_t size) {
    const uint32_t heap = ppc::ld32(base, kHeap);
    ctx.r[3] = heap;
    ctx.r[4] = size;
    ctx.r[5] = 0x10;
    ppc::call_indirect(ctx, base, ppc::ld32(base, ppc::ld32(base, heap) + 0x3C));
    return ctx.r[3];
}

void heap_free(ppc::Context& ctx, uint8_t* base, uint32_t block) {
    const uint32_t heap = ppc::ld32(base, kHeap);
    ctx.r[3] = heap;
    ctx.r[4] = block;
    ppc::call_indirect(ctx, base, ppc::ld32(base, ppc::ld32(base, heap) + 0x6C));
}

uint32_t read_length(ppc::Context& ctx, uint8_t* base, uint32_t reader) {
    ctx.r[3] = reader;
    ppc::call_indirect(ctx, base, ppc::ld32(base, ppc::ld32(base, reader + 0x14) + 0x1C));
    return ctx.r[3];
}

void read_bytes(ppc::Context& ctx, uint8_t* base, uint32_t reader, uint32_t dst, uint32_t n) {
    ctx.r[3] = reader;
    ctx.r[4] = dst;
    ctx.r[5] = n;
    sub_02D93F10(ctx, base);
}

uint32_t guest_copy(ppc::Context& ctx, uint8_t* base, const std::string& s) {
    const uint32_t block = heap_alloc(ctx, base, static_cast<uint32_t>(s.size() + 1));
    if (block) std::memcpy(base + block, s.c_str(), s.size() + 1);
    return block;
}

std::string printable(const std::string& s) {
    std::string out;
    for (char c : s) out += c == '\r' ? '|' : c == '\n' ? ' ' : c;
    return out;
}

// ---- the record --------------------------------------------------------------------------------------------------

// a JP record's field (the JP string in all five slots) -> the Western text, or the converted JP text
void western_text(ppc::Context& ctx, uint8_t* base, uint32_t slots, uint32_t field, uint32_t quest) {
    const Fields* names = field < kFields ? names_for(quest) : nullptr;
    for (uint32_t lang = 0; lang < kLangs; ++lang) {
        const uint32_t old = ppc::ld32(base, slots + 4 * lang);
        const size_t len = old ? std::strlen(reinterpret_cast<const char*>(base + old)) : 0;
        const std::string text = names ? (*names)[field][lang] : old ? sjis_to_utf8(base + old, 2 * len) : std::string();
        if (g_log && lang == 0) std::printf("event quest fix: JP record %u field %u -> \"%s\"%s\n", quest, field, printable(text).c_str(), names ? "" : " (converted)");
        const uint32_t block = guest_copy(ctx, base, text);
        if (!block) continue;
        ppc::st32(base, slots + 4 * lang, block);
        if (old) heap_free(ctx, base, old);
    }
}

PPC_FUNC(read_strings) {
    const uint32_t site = ctx.lr - 4;
    const bool name = site == kNameSite;
    if (!name && std::find(kMoreSites.begin(), kMoreSites.end(), site) == kMoreSites.end()) {
        sub_02076B6C__orig(ctx, base);
        return;
    }
    const ppc::Context saved = ctx;
    const uint32_t slots = ctx.r[4], reader = ctx.r[5];
    bool jp = false;
    uint32_t len = 0;
    for (uint32_t lang = 0; lang < kLangs; ++lang) {
        if (lang == 0 || !jp) len = read_length(ctx, base, reader);  // a JP record: the first string's length for all
        const uint32_t block = heap_alloc(ctx, base, len + 1);
        ppc::st32(base, slots + 4 * lang, block);
        if (lang > 0 && jp) std::memcpy(base + block, base + ppc::ld32(base, slots), len);
        else read_bytes(ctx, base, reader, block, len);
        ppc::st8(base, block + len, 0);
        if (lang != 0) continue;
        if (name) {
            g_record = {reader, 0, 0, false};
            const uint32_t pos = ppc::ld32(base, reader + 8), end = ppc::ld32(base, reader + 0xC);  // buffered data
            if (pos + 4 <= end) {
                const uint32_t p = ppc::ld32(base, reader + 4) + pos;
                if (ppc::ld16(base, p + 2) != 0) g_record = {reader, static_cast<uint32_t>(ppc::ld8(base, p) | ppc::ld8(base, p + 1) << 8), 0, true};
            }
        }
        jp = g_record.reader == reader && g_record.jp;
    }
    if (jp) western_text(ctx, base, slots, g_record.field++, g_record.quest);
    ctx = saved;
}

// ---- the board summary -------------------------------------------------------------------------------------------

// five fixed slots of `size` bytes: the table's strings (file order) to the summary's slots, or slot 0 converted
void board_field(uint8_t* base, uint32_t slots, uint32_t size, const std::array<std::string, kLangs>* texts) {
    const std::string converted = texts ? std::string() : sjis_to_utf8(base + slots, size - 1);
    for (uint32_t k = 0; k < kLangs; ++k) {
        const std::string& s = texts ? (*texts)[k] : converted;
        const size_t n = std::min<size_t>(s.size(), size - 1);
        uint8_t* dst = base + slots + kBoardSlot[k] * size;
        std::memcpy(dst, s.data(), n);
        dst[n] = 0;
    }
}

void to_western(uint8_t* base, uint32_t sum) {
    uint8_t* p = base + sum;
    const uint16_t no = ppc::ld16(base, sum - 4);  // as stored (wire order), compared and copied as is
    std::array<uint16_t, 6> tail{};
    const std::array<uint32_t, 6> from = {0x5E, 0x9E, 0xDE, 0xE0, 0xE2, 0x1DE};
    for (size_t i = 0; i < tail.size(); ++i) tail[i] = ppc::ld16(base, sum + from[i]);
    p[0x1D] = 0;
    p[0x5D] = 0;
    uint8_t objective[0x3E], name[0x1E];
    std::memcpy(objective, p + 0x20, sizeof objective);
    std::memcpy(name, p, sizeof name);
    for (uint32_t k = 0; k < kLangs; ++k) std::memcpy(p + 0x98 + k * 0x3E, objective, sizeof objective);
    for (uint32_t k = 1; k < kLangs; ++k) std::memcpy(p + k * 0x1E, name, sizeof name);
    ppc::st16(base, sum + 0x96, no);
    for (size_t i = 0; i < tail.size(); ++i) ppc::st16(base, sum + 0x1CE + 2 * static_cast<uint32_t>(i), tail[i]);
    const uint32_t quest = p[0x96] | p[0x97] << 8u;  // little endian on the wire
    const Fields* names = names_for(quest);
    board_field(base, sum, 0x1E, names ? &(*names)[0] : nullptr);
    board_field(base, sum + 0x98, 0x3E, names ? &(*names)[1] : nullptr);
    if (g_log)
        std::printf("event quest fix: JP board summary %u -> \"%s\" / \"%s\"%s\n", quest, reinterpret_cast<const char*>(p),
                    reinterpret_cast<const char*>(p + 0x98), names ? "" : " (converted)");
}

PPC_FUNC(summary_from_wire) {
    if (ctx.lr == kBoardCall) {
        const uint32_t sum = ctx.r[3];
        const uint16_t no = ppc::ld16(base, sum - 4);
        if (ppc::ld16(base, sum + 0x96) != no && ppc::ld16(base, sum + 0x1E) == no) to_western(base, sum);
    }
    sub_02059C44__orig(ctx, base);
}

#else  // MH3U_JP: Western records and summaries, and the revival's event quests

constexpr uint32_t kNameRead = 0x02076BCC;  // returns of rQuestData::vf10's string reads (see the top)
constexpr std::array<uint32_t, 5> kMoreReads = {0x02076C58, 0x02076CF4, 0x02076D84, 0x02076E2C, 0x02076EB0};
constexpr uint32_t kBoardCall = 0x0224EB88;    // return of the summary conversion (bl at 0x0224EB84)
constexpr uint32_t kTableCall = 0x021657DC;    // return of FUN_02165630's heap getter call after its quest loop
constexpr uint32_t kResources = 0x102CE7D4;    // the resource manager: vtable +0x64 getResource(dti, path, 1)
constexpr uint32_t kQuestListDti = 0x10311128, kQuestDataDti = 0x103110C8;
constexpr uint32_t kTableHeap = 0x103D5DC4;    // the heap the quest table comes from: vtable +0x3C alloc, +0x6C free
constexpr uint32_t kQuestCount = 0x10314A40;   // quests in the table
constexpr uint32_t kRevivalMax = 150;          // as the pack (it grows the table by 150)
constexpr const char* kQuestDir = "/vol/content/nativeCafe/quest";

struct Record {
    uint32_t reader = 0;
    bool west = false;
} g_record;

PPC_FUNC(stream_read) {
    const uint32_t lr = ctx.lr;
    const bool name = lr == kNameRead;
    if (!name && std::find(kMoreReads.begin(), kMoreReads.end(), lr) == kMoreReads.end()) {
        sub_02D93868__orig(ctx, base);
        return;
    }
    const uint32_t reader = ctx.r[3];
    sub_02D93868__orig(ctx, base);
    if (name) {
        g_record = {reader, false};
        const uint32_t pos = ppc::ld32(base, reader + 8), end = ppc::ld32(base, reader + 0xC);  // buffered data
        if (pos + 4 <= end) g_record.west = ppc::ld16(base, ppc::ld32(base, reader + 4) + pos + 2) == 0;
        if (g_log && g_record.west) std::printf("event quest fix: Western quest record\n");
    }
    if (g_record.reader != reader || !g_record.west) return;
    const ppc::Context saved = ctx;
    ctx.r[1] -= 0x60;
    const uint32_t scratch = ctx.r[1] + 0x10;  // 0x40 bytes on the guest stack
    for (int lang = 1; lang < 5; ++lang) {
        ctx.r[3] = reader;
        sub_02D93C88(ctx, base);  // the u32 length
        for (int32_t left = static_cast<int32_t>(ctx.r[3]); left > 0;) {
            const uint32_t n = static_cast<uint32_t>(std::min<int32_t>(left, 0x40));
            left -= static_cast<int32_t>(n);
            ctx.r[3] = reader;
            ctx.r[4] = scratch;
            ctx.r[5] = n;
            sub_02D93868__orig(ctx, base);
        }
    }
    ctx = saved;
}

// a Western summary (five names at +0, the number at +0x96, five objectives at +0x98, six u16 at +0x1CE) in the JP
// layout (one name, the number at +0x1E, one objective at +0x20, the six u16 at +0x5E +0x9E +0xDE +0xE0 +0xE2 +0x1DE)
void to_jp(uint8_t* base, uint32_t sum, uint16_t no) {
    uint8_t* p = base + sum;
    std::array<uint16_t, 6> tail{};
    for (uint32_t i = 0; i < tail.size(); ++i) tail[i] = ppc::ld16(base, sum + 0x1CE + 2 * i);
    std::memmove(p + 0x20, p + 0x98, 0x3E);
    std::memset(p + 0x60, 0, 0x17E);
    p[0x1D] = 0;
    p[0x5D] = 0;
    ppc::st16(base, sum + 0x1E, no);
    const std::array<uint32_t, 6> to = {0x5E, 0x9E, 0xDE, 0xE0, 0xE2, 0x1DE};
    for (size_t i = 0; i < tail.size(); ++i) ppc::st16(base, sum + to[i], tail[i]);
    if (g_log) std::printf("event quest fix: Western board summary -> \"%s\"\n", reinterpret_cast<const char*>(p));
}

PPC_FUNC(summary_from_wire) {
    if (ctx.lr == kBoardCall) {
        const uint32_t sum = ctx.r[3];
        const uint16_t no = ppc::ld16(base, sum - 4);
        if (ppc::ld16(base, sum + 0x1E) != no && ppc::ld16(base, sum + 0x96) == no) to_jp(base, sum, no);
    }
    sub_02059CD4__orig(ctx, base);
}

// the revival's event quests appended to the quest table (see the top); r31 = FUN_02165630's this
void add_revival_quests(ppc::Context& ctx, uint8_t* base, uint32_t self) {
    std::vector<std::string> names = g_files.list ? g_files.list(kQuestDir) : std::vector<std::string>();
    auto has = [&](const std::string& n) { return std::find(names.begin(), names.end(), n) != names.end(); };
    if (!has("revival.list")) return;
    const ppc::Context saved = ctx;
    ctx.r[1] -= 0x80;
    const uint32_t path = ctx.r[1] + 0x10;  // 0x40 bytes on the guest stack
    auto resource = [&](uint32_t dti, const std::string& p) {
        std::memcpy(base + path, p.c_str(), p.size() + 1);
        const uint32_t mgr = ppc::ld32(base, kResources);
        ctx.r[3] = mgr;
        ctx.r[4] = dti;
        ctx.r[5] = path;
        ctx.r[6] = 1;
        ppc::call_indirect(ctx, base, ppc::ld32(base, ppc::ld32(base, mgr) + 0x64));
        return ctx.r[3];
    };
    const uint32_t heap = ppc::ld32(base, kTableHeap);
    const uint32_t list = resource(kQuestListDti, "quest\\revival");
    const uint32_t listed = list ? std::min(ppc::ld32(base, list + 0x64), kRevivalMax) : 0;
    uint32_t count = ppc::ld32(base, kQuestCount), added = 0;
    const uint32_t old = ppc::ld32(base, self + 0x48);
    uint32_t table = 0;
    if (listed && old) {
        ctx.r[3] = heap;
        ctx.r[4] = (count + listed + 1) * 4;
        ctx.r[5] = 0x10;
        ppc::call_indirect(ctx, base, ppc::ld32(base, ppc::ld32(base, heap) + 0x3C));
        table = ctx.r[3];
    }
    if (table) {
        std::memcpy(base + table, base + old, count * 4);
        const uint32_t entries = ppc::ld32(base, list + 0x70);
        for (uint32_t i = 0; i < listed; ++i) {
            const uint32_t no = ppc::ld32(base, ppc::ld32(base, entries + 4 * i) + 4);
            char file[32];
            std::snprintf(file, sizeof file, "q_%05u", no);
            const uint32_t quest = has(std::string(file) + ".quest") ? resource(kQuestDataDti, std::string("quest\\") + file) : 0;
            if (g_log) std::printf("event quest fix: revival quest %05u %s\n", no, quest ? "loaded" : "missing");
            if (quest) ppc::st32(base, table + 4 * (count + added++), quest);
        }
        ppc::st32(base, table + 4 * (count + added), 0);
        ppc::st32(base, self + 0x48, table);
        ppc::st32(base, kQuestCount, count + added);
        ctx.r[3] = heap;
        ctx.r[4] = old;
        ppc::call_indirect(ctx, base, ppc::ld32(base, ppc::ld32(base, heap) + 0x6C));
    }
    std::printf("event quest fix: %u revival event quests loaded (%u listed)\n", added, listed);
    ctx = saved;
}

PPC_FUNC(quest_table_heap) {
    if (ctx.lr == kTableCall) add_revival_quests(ctx, base, ctx.r[31]);
    sub_02D637A8__orig(ctx, base);
}

#endif  // MH3U_JP

bool env_on(const char* name, bool fallback) {
    char* v = nullptr;
    size_t n = 0;
    bool on = fallback;
    if (_dupenv_s(&v, &n, name) == 0 && v) on = std::strcmp(v, "0") != 0;
    std::free(v);
    return on;
}

}  // namespace

#if !MH3U_JP
const QuestText* jp_quest_text(uint32_t quest) {
    const auto it = kJpNames.find(quest);
    return it == kJpNames.end() ? nullptr : &it->second;
}
#endif

void register_event_quest_fix(EventQuestFiles files) {
    if (!env_on("MH3U_EVENT_QUEST_FIX", true)) {
        std::printf("event quest fix: off (MH3U_EVENT_QUEST_FIX=0)\n");
        return;
    }
    g_files = std::move(files);
    g_log = env_on("MH3U_EVENT_QUEST_FIX_LOG", false);
#if MH3U_JP
    ppc::set_override(0x02D93868, &stream_read);
    ppc::set_override(0x02059CD4, &summary_from_wire);
    ppc::set_override(0x02D637A8, &quest_table_heap);
#else
    ppc::set_override(0x02076B6C, &read_strings);
    ppc::set_override(0x02059C44, &summary_from_wire);
#endif
}

}  // namespace mh3u::game
