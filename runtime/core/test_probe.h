// Addresses game code publishes for automated tests: the MH3U_CONTROL status file lists them (runtime/os/test_control
// .cpp), so a test reading guest memory from outside finds objects only the hooks know, e.g. the start menu widget
// ("startmenu", src/game/boot_prompts.cpp) whose +0x318 is Character Select's cursor. Written only when a value
// changes; costs nothing worth counting when no test runs.
#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>

namespace mh3u::core {

inline std::mutex g_probe_mutex;
inline std::map<std::string, uint32_t> g_probes;

inline void publish_probe(const char* key, uint32_t value) {
    std::lock_guard g(g_probe_mutex);
    g_probes[key] = value;
}

template <class F>
void for_each_probe(F f) {
    std::lock_guard g(g_probe_mutex);
    for (const auto& [k, v] : g_probes) f(k, v);
}

}  // namespace mh3u::core
