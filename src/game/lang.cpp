#include "lang.h"

#include <cstdio>
#include <unordered_map>

namespace mh3u::game {
namespace {

struct Pair {
    const char* en;
    const char* text;
};
constexpr Pair kJa[] = {
#include "lang_ja.inc"
    {nullptr, nullptr},
};

std::string g_language = "en";
std::unordered_map<std::string, std::string> g_table;

std::string unix_breaks(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
        if (!(s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n')) out += s[i];
    return out;
}

std::string dos_breaks(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\n') out += '\r';
        out += c;
    }
    return out;
}

}  // namespace

void set_language(const std::string& code) {
    g_language = code;
    g_table.clear();
    if (code == "ja")
        for (const Pair& p : kJa)
            if (p.en) g_table.emplace(p.en, p.text);
    std::printf("lang: %s (%zu texts)\n", g_language.c_str(), g_table.size());
}

const std::string& language() { return g_language; }

std::string tr(const std::string& english) {
    if (g_table.empty()) return english;
    const bool dos = english.find("\r\n") != std::string::npos;
    auto it = g_table.find(dos ? unix_breaks(english) : english);
    if (it == g_table.end()) return english;
    return dos ? dos_breaks(it->second) : it->second;
}

std::string tr_fmt(const std::string& english_template, std::initializer_list<std::string> args) {
    std::string s = tr(english_template);
    int n = 1;
    for (const std::string& a : args) {
        const std::string key = "{" + std::to_string(n++) + "}";
        for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at + a.size())) s.replace(at, key.size(), a);
    }
    return s;
}

}  // namespace mh3u::game
