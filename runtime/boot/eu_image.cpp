// European v32 data -> US v32 data (eu_image.h). Rules, found by diffing the two executables section by section
// (MH3U revival scripts/eu_to_us_data.py, which reaches the same bytes from the files):
//   1. every relocated word (ADDR32) in .rodata / .data that points into .text: the EU code address -> the US one.
//      EU .text is US .text moved by +4 up to the region code, then -0x8C inside it (after its first block, which has
//      no US twin and which no data points into) and -0x88 after it.
//   2. a .rodata run sits 4 bytes later in EU (0x1001D760..0x1001DB08): moved back, pointers into it with it.
//   3. the product code at 0x10000000 (AHDP -> AHDE), "eu" -> "us" in five path strings, the build's time of day.
#include "eu_image.h"

#include <cstdint>
#include <cstring>

#include "game_image.h"
#include "loader.h"

namespace mh3u::boot {
namespace {

struct Range {
    uint32_t eu_begin, eu_end;
    int32_t to_us;
};
constexpr Range kCode[] = {{0x02000020, 0x02001600, 0},
                           {0x02001604, 0x0211A9B0, -4},
                           {0x0211AD18, 0x0211DDB4, 0x8C},
                           {0x0211DF4C, 0x03196400, 0x88}};
constexpr uint32_t kRunBegin = 0x1001D760, kRunEnd = 0x1001DB08;  // EU addresses; US = 4 lower, US 0x1001DB04 = 0
struct Fix {
    uint32_t us_addr;
    const char* eu;
    const char* us;
};
constexpr Fix kFixes[] = {{0x10000000, "AHDP", "AHDE"},     {0x1001A9A8, "\\eu\\", "\\us\\"},
                          {0x1001D2DA, "eu", "us"},         {0x1002189E, "eu", "us"},
                          {0x100218AE, "eu", "us"},         {0x10028094, "eu", "us"},
                          {0x100882E8, "0:11:26", "0:38:21"}};
// The US v32 sections as the loader leaves them (every relocation applied)
constexpr const char* kUsRodataSha1 = "d216a824dac59a1e012fa3b9aa8a2a374f28d7a3";
constexpr const char* kUsDataSha1 = "ec84d27c60350be976cab7e54ce2625ff04d0ac3";
constexpr uint8_t R_PPC_ADDR32 = 1;

uint32_t be32(const std::vector<uint8_t>& d, size_t o) {
    return uint32_t{d[o]} << 24 | uint32_t{d[o + 1]} << 16 | uint32_t{d[o + 2]} << 8 | d[o + 3];
}
void put32(std::vector<uint8_t>& d, size_t o, uint32_t v) {
    d[o] = static_cast<uint8_t>(v >> 24);
    d[o + 1] = static_cast<uint8_t>(v >> 16);
    d[o + 2] = static_cast<uint8_t>(v >> 8);
    d[o + 3] = static_cast<uint8_t>(v);
}

}  // namespace

bool eu_data_to_us(recomp::Image& img, std::string* error) {
    auto fail = [&](std::string why) {
        if (error) *error = "European release: " + std::move(why);
        return false;
    };
    auto& secs = img.elf.sections;
    auto find = [&](const std::string& name) -> recomp::Section* {
        for (auto& s : secs)
            if (s.name == name) return &s;
        return nullptr;
    };
    const recomp::Section* text = find(".text");
    if (!text) return fail("no .text");
    for (const char* name : {".rodata", ".data"}) {
        recomp::Section* sec = find(name);
        const recomp::Section* rela = find(std::string(".rela") + name);
        if (!sec || !rela) return fail(std::string("no ") + name);
        auto& d = sec->data;
        for (size_t o = 0; o + 12 <= rela->data.size(); o += 12) {
            const uint32_t site = be32(rela->data, o), type = be32(rela->data, o + 4) & 0xFF;
            if (type != R_PPC_ADDR32) return fail(std::string("unexpected relocation type in ") + name);
            if (site < sec->addr || site - sec->addr + 4 > d.size()) return fail(std::string("relocation outside ") + name);
            const size_t off = site - sec->addr;
            uint32_t v = be32(d, off);
            if (v >= text->addr && v < text->addr + text->size) {
                const Range* r = nullptr;
                for (const Range& c : kCode)
                    if (v >= c.eu_begin && v < c.eu_end) r = &c;
                if (!r) return fail("a pointer into the European-only code (" + std::to_string(v) + ")");
                put32(d, off, v + static_cast<uint32_t>(r->to_us));
            } else if (v >= kRunBegin && v < kRunEnd) {
                put32(d, off, v - 4);
            }
        }
        if (std::string(name) == ".rodata") {
            const size_t begin = kRunBegin - sec->addr, end = kRunEnd - sec->addr;
            if (end > d.size()) return fail("short .rodata");
            std::memmove(d.data() + begin - 4, d.data() + begin, end - begin);
            std::memset(d.data() + end - 4, 0, 4);
            for (const Fix& f : kFixes) {
                const size_t at = f.us_addr - sec->addr, n = std::strlen(f.eu);
                if (at + n > d.size() || std::memcmp(d.data() + at, f.eu, n) != 0) return fail("unexpected bytes in .rodata");
                std::memcpy(d.data() + at, f.us, n);
            }
        }
        const std::string got = fs::sha1_hex(d.data(), d.size());
        if (got != (std::string(name) == ".rodata" ? kUsRodataSha1 : kUsDataSha1))
            return fail(std::string(name) + " did not become the US data (SHA-1 " + got + ")");
    }
    return true;
}

}  // namespace mh3u::boot
