// Game addresses for the build's executable. The hand-written code names US v1.3 addresses (the Cemu / Ghidra ones);
// G(us) is that address in the executable being built: the same in the US build, the matching JP v96 one in the
// JP build (MH3U_JP, table generated into jp_symbols.h by the workspace's scripts/chacha_jp/gen_port.py). A US
// address with no JP counterpart stops the JP build. V(us, jp) picks a hand-checked per-version value (a struct
// offset that moved in JP).
#pragma once

#include <cstdint>

#include "originals.h"  // the overridden functions as the game has them: sub_XXXXXXXX__orig

#if MH3U_JP
#include "jp_symbols.h"
#endif

namespace mh3u::game {

#if MH3U_JP
inline constexpr bool kJpGame = true;  // the JP build
#else
inline constexpr bool kJpGame = false;
#endif

consteval uint32_t G(uint32_t us) {
#if MH3U_JP
    for (const auto& p : jp::kJpAddresses)
        if (p.us == us) return p.jp;
    throw "a US address without a JP counterpart (run gen_port.py, or port this by hand)";
#else
    return us;
#endif
}

// An sLobby field offset. JP's sLobby is shorter: fields +0x144..+0x543C sit 0x104 lower, +0x5450..+0x7FEC 0x100
// lower (data/loclac_port.md; every sLobby displacement the aligned US / JP code shows agrees, hook_triage.py). Fields
// in between or past those ranges have no known JP place: the JP build stops.
consteval uint32_t Lobby(uint32_t us) {
#if MH3U_JP
    if (us < 0x40) return us;
    if (us >= 0x144 && us <= 0x543C) return us - 0x104;
    if (us >= 0x5450 && us <= 0x7FEC) return us - 0x100;
    throw "an sLobby offset with no known JP place";
#else
    return us;
#endif
}

consteval uint32_t V(uint32_t us, [[maybe_unused]] uint32_t jp) {
#if MH3U_JP
    return jp;
#else
    return us;
#endif
}

}  // namespace mh3u::game
