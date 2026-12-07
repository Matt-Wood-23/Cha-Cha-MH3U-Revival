// Pure clipboard text cleaner for text entry paste (no SDL or game dependency).
#include "text_paste.h"

#include <array>
#include <cstdint>

namespace mh3u::input {
namespace {

constexpr uint32_t kInvalidCp = 0xFFFFFFFFu;

bool is_cont(uint8_t b) { return (b & 0xC0u) == 0x80u; }

// Decodes one valid Unicode scalar value from utf8[i..], advancing i.
// Returns kInvalidCp and advances by 1 byte on malformed, overlong, or surrogate sequences.
uint32_t next_codepoint(std::string_view s, size_t& i) {
    const uint8_t b0 = static_cast<uint8_t>(s[i]);
    if (b0 < 0x80u) {
        ++i;
        return b0;
    }
    if ((b0 & 0xE0u) == 0xC0u) {
        if (i + 1 < s.size()) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            if (is_cont(b1)) {
                const uint32_t cp = (static_cast<uint32_t>(b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
                if (cp >= 0x80u) {
                    i += 2;
                    return cp;
                }
            }
        }
        ++i;
        return kInvalidCp;
    }
    if ((b0 & 0xF0u) == 0xE0u) {
        if (i + 2 < s.size()) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
            if (is_cont(b1) && is_cont(b2)) {
                const uint32_t cp = (static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                                    (static_cast<uint32_t>(b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
                if (cp >= 0x800u && !(cp >= 0xD800u && cp <= 0xDFFFu)) {
                    i += 3;
                    return cp;
                }
            }
        }
        ++i;
        return kInvalidCp;
    }
    if ((b0 & 0xF8u) == 0xF0u) {
        if (i + 3 < s.size()) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
            const uint8_t b3 = static_cast<uint8_t>(s[i + 3]);
            if (is_cont(b1) && is_cont(b2) && is_cont(b3)) {
                const uint32_t cp = (static_cast<uint32_t>(b0 & 0x07u) << 18) |
                                    (static_cast<uint32_t>(b1 & 0x3Fu) << 12) |
                                    (static_cast<uint32_t>(b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
                if (cp >= 0x10000u && cp <= 0x10FFFFu) {
                    i += 4;
                    return cp;
                }
            }
        }
        ++i;
        return kInvalidCp;
    }
    ++i;
    return kInvalidCp;
}

// Tabs, CR, LF, ASCII space, NBSP, and Unicode line/paragraph separators collapse to ' '.
// Online chat packets are tab-separated, so \t, \r and \n must never pass through.
bool is_ascii_space_or_break(uint32_t cp) {
    return cp == 0x09u || cp == 0x0Au || cp == 0x0Du || cp == 0x20u || cp == 0xA0u || cp == 0x2028u || cp == 0x2029u;
}

// Printable ASCII excluding '<' and '>': cGUIMessageAnalyzer (sub_02AEE038) treats '<' as
// markup and has an unbounded scan on unclosed "<TAG ", and soft_keyboard.cpp renders the
// live entry string directly before sub_0211BDC4 runs on confirm.
bool is_safe_ascii(uint32_t cp) { return cp >= 0x21u && cp <= 0x7Eu && cp != '<' && cp != '>'; }

// US/EU build (EN/FR/DE/ES/IT): printable ASCII (minus < >), printable Latin-1 Supplement
// (minus soft hyphen U+00AD), and ISO-8859-15 / Windows-1252 Western additions.
bool allowed_us(uint32_t cp) {
    if (is_safe_ascii(cp)) return true;
    if (cp >= 0x00A1u && cp <= 0x00FFu && cp != 0x00ADu) return true;
    return cp == 0x0152u || cp == 0x0153u || cp == 0x0178u || cp == 0x20ACu;
}

// JP build: printable ASCII (minus < >) plus Japanese scripts and JIS X 0208 punctuation
// and symbols verified from soft_keyboard.cpp, lang_ja.inc, and sub_0211D604 / sub_0211BDC4.
bool allowed_jp(uint32_t cp) {
    if (is_safe_ascii(cp)) return true;
    // Hiragana: exclude U+3094..U+3096 (ゔ ゕ ゖ), which soft_keyboard.cpp leaves out for font_jpn.
    if ((cp >= 0x3041u && cp <= 0x3093u) || (cp >= 0x309Bu && cp <= 0x309Eu)) return true;
    // Katakana (includes ヴ ヵ ヶ ・ ー ヽ ヾ).
    if (cp >= 0x30A1u && cp <= 0x30FEu) return true;
    // CJK symbols and punctuation (JIS X 0208 subset; U+3000 is handled in space logic).
    if ((cp >= 0x3001u && cp <= 0x3003u) || (cp >= 0x3005u && cp <= 0x3015u) || cp == 0x301Cu) return true;
    // CJK Unified Ideographs (contains JIS X 0208 Level 1 & 2 kanji).
    if (cp >= 0x4E00u && cp <= 0x9FFFu) return true;
    // Full-width ASCII, punctuation, and currency symbols (e.g. ＜ ＞ ！ ～ ￥).
    if ((cp >= 0xFF01u && cp <= 0xFF5Eu) || (cp >= 0xFFE0u && cp <= 0xFFE5u)) return true;
    // JIS X 0208 symbols (Latin-1 subset from sub_0211D604, dashes/quotes/ellipsis, arrows, shapes, ☆♪).
    switch (cp) {
        case 0x00A2u: case 0x00A3u: case 0x00A7u: case 0x00A8u: case 0x00ACu:
        case 0x00B0u: case 0x00B1u: case 0x00B4u: case 0x00B6u: case 0x00D7u: case 0x00F7u:
        case 0x2010u: case 0x2014u: case 0x2015u:
        case 0x2018u: case 0x2019u: case 0x201Cu: case 0x201Du:
        case 0x2025u: case 0x2026u: case 0x2032u: case 0x2033u: case 0x203Bu: case 0x2103u:
        case 0x2190u: case 0x2191u: case 0x2192u: case 0x2193u:
        case 0x25A0u: case 0x25A1u: case 0x25B2u: case 0x25B3u:
        case 0x25BCu: case 0x25BDu: case 0x25C6u: case 0x25C7u:
        case 0x25CBu: case 0x25CEu: case 0x25CFu:
        case 0x2605u: case 0x2606u: case 0x2640u: case 0x2642u:
        case 0x266Au: case 0x266Du: case 0x266Fu:
            return true;
        default:
            return false;
    }
}

// Half-width katakana U+FF61..U+FF9F mapped to full-width equivalents (matching sub_0211BDC4).
constexpr std::array<char16_t, 63> kHalfKana = {
    0x3002u, 0x300Cu, 0x300Du, 0x3001u, 0x30FBu, 0x30F2u, 0x30A1u, 0x30A3u,
    0x30A5u, 0x30A7u, 0x30A9u, 0x30E3u, 0x30E5u, 0x30E7u, 0x30C3u, 0x30FCu,
    0x30A2u, 0x30A4u, 0x30A6u, 0x30A8u, 0x30AAu,
    0x30ABu, 0x30ADu, 0x30AFu, 0x30B1u, 0x30B3u,
    0x30B5u, 0x30B7u, 0x30B9u, 0x30BBu, 0x30BDu,
    0x30BFu, 0x30C1u, 0x30C4u, 0x30C6u, 0x30C8u,
    0x30CAu, 0x30CBu, 0x30CCu, 0x30CDu, 0x30CEu,
    0x30CFu, 0x30D2u, 0x30D5u, 0x30D8u, 0x30DBu,
    0x30DEu, 0x30DFu, 0x30E0u, 0x30E1u, 0x30E2u,
    0x30E4u, 0x30E6u, 0x30E8u,
    0x30E9u, 0x30EAu, 0x30EBu, 0x30ECu, 0x30EDu,
    0x30EFu, 0x30F3u, 0x309Bu, 0x309Cu,
};

char16_t combine_dakuten(char16_t c) {
    if (c == 0x30A6u) return 0x30F4u;  // ウ -> ヴ
    switch (c) {
        case 0x30ABu: case 0x30ADu: case 0x30AFu: case 0x30B1u: case 0x30B3u:  // カ..コ
        case 0x30B5u: case 0x30B7u: case 0x30B9u: case 0x30BBu: case 0x30BDu:  // サ..ソ
        case 0x30BFu: case 0x30C1u: case 0x30C4u: case 0x30C6u: case 0x30C8u:  // タ..ト
        case 0x30CFu: case 0x30D2u: case 0x30D5u: case 0x30D8u: case 0x30DBu:  // ハ..ホ
            return static_cast<char16_t>(c + 1u);
        default:
            return 0;
    }
}

char16_t combine_handakuten(char16_t c) {
    switch (c) {
        case 0x30CFu: case 0x30D2u: case 0x30D5u: case 0x30D8u: case 0x30DBu:  // ハ..ホ
            return static_cast<char16_t>(c + 2u);
        default:
            return 0;
    }
}

}  // namespace

std::u16string clean_paste_text(std::string_view utf8, size_t existing_len, size_t max_len, bool jp) {
    const bool limited = max_len > 0;
    if (limited && existing_len >= max_len) return {};
    const size_t cap = limited ? max_len - existing_len : 0;

    std::u16string out;
    if (limited) out.reserve(cap < utf8.size() ? cap : utf8.size());
    else out.reserve(utf8.size());

    // Deferred space emission: automatically trims leading/trailing spaces and collapses runs
    // across whitespace and dropped characters without scanning past the limit unnecessarily.
    char16_t pending_space = 0;
    bool last_hw_kana = false;

    const auto append_char = [&](char16_t ch) -> bool {
        if (limited && out.size() >= cap) return false;
        if (pending_space) {
            out.push_back(pending_space);
            pending_space = 0;
            if (limited && out.size() >= cap) return false;
        }
        out.push_back(ch);
        return true;
    };

    for (size_t i = 0; i < utf8.size();) {
        const uint32_t cp = next_codepoint(utf8, i);
        if (cp == kInvalidCp || cp >= 0x10000u) {
            last_hw_kana = false;
            continue;
        }
        if (is_ascii_space_or_break(cp) || (!jp && cp == 0x3000u)) {
            last_hw_kana = false;
            if (!out.empty() && !pending_space) pending_space = u' ';
            continue;
        }
        if (jp && cp == 0x3000u) {
            last_hw_kana = false;
            if (!out.empty() && !pending_space) pending_space = u'\u3000';
            continue;
        }
        if (jp && cp >= 0xFF61u && cp <= 0xFF9Fu) {
            if ((cp == 0xFF9Eu || cp == 0xFF9Fu) && last_hw_kana && !out.empty() && !pending_space) {
                const char16_t combined = cp == 0xFF9Eu ? combine_dakuten(out.back()) : combine_handakuten(out.back());
                if (combined) {
                    out.back() = combined;
                    last_hw_kana = false;
                    continue;
                }
            }
            const char16_t mapped = kHalfKana[cp - 0xFF61u];
            if (!append_char(mapped)) break;
            last_hw_kana = cp != 0xFF9Eu && cp != 0xFF9Fu;
            continue;
        }
        last_hw_kana = false;
        if (!(jp ? allowed_jp(cp) : allowed_us(cp))) continue;
        if (!append_char(static_cast<char16_t>(cp))) break;
    }
    return out;
}

}  // namespace mh3u::input
