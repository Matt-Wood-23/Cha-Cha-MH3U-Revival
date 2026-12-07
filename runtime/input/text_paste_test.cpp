// Unit tests for clipboard paste text cleaning (no SDL or game dependency).
#include "text_paste.h"

#include <cstdio>
#include <string>
#include <string_view>

namespace in = mh3u::input;

namespace {

std::string hex_u16(std::u16string_view s) {
    std::string out;
    char buf[16];
    for (char16_t c : s) {
        if (c >= 0x20 && c <= 0x7E) {
            out.push_back(static_cast<char>(c));
        } else {
            std::snprintf(buf, sizeof(buf), "\\u%04X", static_cast<unsigned>(c));
            out += buf;
        }
    }
    return out;
}

}  // namespace

int main() {
    int fails = 0;
    const auto expect = [&](std::u16string_view got, std::u16string_view want, const char* what) {
        if (got != want) {
            std::fprintf(stderr, "FAIL %s:\n  got : \"%s\"\n  want: \"%s\"\n", what, hex_u16(got).c_str(), hex_u16(want).c_str());
            ++fails;
        }
    };
    const auto assert_no_protocol_breaks = [&](std::u16string_view got, const char* what) {
        for (char16_t c : got) {
            if (c == u'\t' || c == u'\r' || c == u'\n' || c < 0x20 || (c >= 0x7F && c <= 0x9F) || c == u'<' || c == u'>') {
                std::fprintf(stderr, "FAIL %s: forbidden char U+%04X leaked\n", what, static_cast<unsigned>(c));
                ++fails;
                return;
            }
        }
    };

    // 1. Empty and whitespace-only clipboards.
    expect(in::clean_paste_text("", 0, 30, false), u"", "empty clipboard (US)");
    expect(in::clean_paste_text("", 0, 30, true), u"", "empty clipboard (JP)");
    expect(in::clean_paste_text("   \t\r\n  \xC2\xA0  ", 0, 30, false), u"", "whitespace-only (US)");
    expect(in::clean_paste_text(" \t\r\n\xE3\x80\x80 ", 0, 30, true), u"", "whitespace-only with ideographic space (JP)");

    // 2. Tabs, CR, LF, CRLF, runs of spaces, leading/trailing spaces.
    {
        const std::u16string r = in::clean_paste_text("  hello\tworld\r\nfrom\nline\rfour   ", 0, 0, false);
        expect(r, u"hello world from line four", "tabs and newlines collapsed and trimmed");
        assert_no_protocol_breaks(r, "tabs and newlines");
    }
    expect(in::clean_paste_text("a\t\t\r\n\n   b", 0, 30, false), u"a b", "mixed whitespace run collapses to one space");
    expect(in::clean_paste_text("a\xC2\xA0\xE2\x80\xA8\xE2\x80\xA9""b", 0, 30, false), u"a b", "NBSP and Unicode line/para separators");

    // 3. Long paste cut at max_len and unlimited max_len == 0.
    expect(in::clean_paste_text("0123456789abcdefghij0123456789EXTRA", 0, 30, false), u"0123456789abcdefghij0123456789", "long paste cut at 30");
    expect(in::clean_paste_text("HunterNameTooLong", 0, 10, false), u"HunterName", "hunter name cut at 10");
    expect(in::clean_paste_text("0123456789abcdefghij0123456789EXTRA", 0, 0, false), u"0123456789abcdefghij0123456789EXTRA", "max_len 0 is unlimited");

    // 4. Paste into almost-full, full, and over-full entries.
    expect(in::clean_paste_text("  abcdef  ", 27, 30, false), u"abc", "almost full entry (3 left)");
    expect(in::clean_paste_text("hello", 30, 30, false), u"", "already full entry");
    expect(in::clean_paste_text("hello", 35, 30, false), u"", "over-full entry");
    expect(in::clean_paste_text("hello world", 0, 6, false), u"hello ", "cut lands on interior space");
    expect(in::clean_paste_text("hello   ", 0, 6, false), u"hello", "trailing spaces trimmed before cut");

    // 5. Control characters, BOM, soft hyphen, zero-width space, markup angle brackets.
    {
        static constexpr char kWithControls[] = "ab\0cd\x07\x1B\x7F\xC2\x85\xC2\xAD\xE2\x80\x8B\xEF\xBB\xBF" "ef";
        const std::u16string r = in::clean_paste_text(std::string_view(kWithControls, sizeof(kWithControls) - 1), 0, 30, false);
        expect(r, u"abcdef", "control chars, NUL, C1, soft hyphen, ZWSP, BOM dropped");
        assert_no_protocol_breaks(r, "control chars");
    }
    expect(in::clean_paste_text("<COLO 1>hi & bye</COLO>", 0, 40, false), u"COLO 1hi & bye/COLO", "ASCII < and > dropped, & kept (US)");
    expect(in::clean_paste_text("<COLO unclosed", 0, 40, true), u"COLO unclosed", "unclosed < dropped (JP)");
    expect(in::clean_paste_text("＜全角＞", 0, 40, true), u"＜全角＞", "full-width angle brackets kept (JP)");
    expect(in::clean_paste_text("＜全角＞", 0, 40, false), u"", "full-width angle brackets dropped (US)");

    // 6. Characters a build cannot show: emoji, non-BMP, unsupported scripts, invalid UTF-8.
    expect(in::clean_paste_text("hi \xF0\x9F\x98\x80 there \xE2\x9D\xA4!", 0, 40, false), u"hi there !", "emoji dropped and surrounding spaces collapsed (US)");
    expect(in::clean_paste_text("hi \xF0\x9F\x98\x80 there", 0, 40, true), u"hi there", "SMP emoji dropped (JP)");
    expect(in::clean_paste_text("Привет мир Hello", 0, 40, false), u"Hello", "Cyrillic dropped (US)");
    expect(in::clean_paste_text("Привет мир Hello", 0, 40, true), u"Hello", "Cyrillic dropped (JP)");
    expect(in::clean_paste_text("\xFF\xFE\xC0\xAF\xED\xA0\x80ok\xE2\x82", 0, 40, false), u"ok", "invalid, overlong, surrogate, truncated UTF-8 dropped");

    // 7. Western European Latin characters in US/EU vs JP build.
    expect(in::clean_paste_text("¡Hola señor! Café über Œuvre 10€", 0, 50, false), u"¡Hola señor! Café über Œuvre 10€", "EU accented Latin kept (US/EU)");
    expect(in::clean_paste_text("Café 2×3=6 ±1°", 0, 50, true), u"Caf 2×3=6 ±1°", "EU accents dropped, JIS symbols kept (JP)");

    // 8. Japanese text in JP build vs US build.
    expect(in::clean_paste_text("こんにちは、狩りに行こう！", 0, 30, true), u"こんにちは、狩りに行こう！", "Japanese hiragana/kanji/punct kept (JP)");
    expect(in::clean_paste_text("こんにちは、狩りに行こう！", 0, 30, false), u"", "Japanese dropped completely (US)");
    expect(in::clean_paste_text("こんにちは Hello 世界", 0, 30, false), u"Hello", "mixed JP+EN keeps trimmed English (US)");
    expect(in::clean_paste_text("こんにちは Hello 世界", 0, 30, true), u"こんにちは Hello 世界", "mixed JP+EN keeps both (JP)");
    expect(in::clean_paste_text("英語と日本語☆♪…１２３", 0, 30, true), u"英語と日本語☆♪…１２３", "JP symbols and full-width digits kept (JP)");
    expect(in::clean_paste_text("　あいう　えお　", 0, 30, true), u"あいう　えお", "interior full-width space kept, ends trimmed (JP)");
    expect(in::clean_paste_text("Hello　World", 0, 30, false), u"Hello World", "full-width space normalized to ASCII space (US)");

    // 9. Hiragana ゔ ゕ ゖ excluded vs katakana ヴ ヵ ヶ kept in JP (matches soft_keyboard.cpp).
    expect(in::clean_paste_text("あゔゕゖヴヵヶ", 0, 30, true), u"あヴヵヶ", "hiragana ゔゕゖ dropped, katakana ヴヵヶ kept (JP)");

    // 10. Half-width katakana converted to full-width in JP (including combining marks), dropped in US.
    expect(in::clean_paste_text("ﾓﾝﾊﾝ ｶﾞﾝﾗﾝｽ ﾊﾟｰﾃｨ ｳﾞｫﾙ", 0, 30, true), u"モンハン ガンランス パーティ ヴォル", "half-width katakana converted (JP)");
    expect(in::clean_paste_text("ﾓﾝﾊﾝ ｶﾞﾝﾗﾝｽ", 0, 30, false), u"", "half-width katakana dropped (US)");
    expect(in::clean_paste_text("ｶﾞｱ", 0, 1, true), u"ガ", "half-width voiced mark combines at max_len boundary (JP)");
    expect(in::clean_paste_text("ｶ ﾞ", 0, 10, true), u"カ ゛", "half-width voiced mark does not combine across space (JP)");

    // 11. JP length counting in UTF-16 units with existing text.
    expect(in::clean_paste_text("一二三四五六", 7, 10, true), u"一二三", "JP paste into almost-full field");

    std::printf("%s\n", fails ? "text_paste: FAILED" : "text_paste: ok");
    return fails ? 1 : 0;
}
