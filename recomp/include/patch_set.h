// Compiled Cemu code/data patch sets (recomp/out/patches.cpp, recomp/support/imports.cpp).
// Kept separate from ppc_context.h so unpatched recompiled translation units do not depend on it.
#pragma once

#include "ppc_context.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mh3u::ppc {

// Runtime switch for a compiled patch set (e.g. "loclac"). Stable pointer; defaults to false.
std::atomic<bool>* patch_enabled_slot(const char* patch_name);
void set_patch_enabled(const char* patch_name, bool on);
bool patch_enabled(const char* patch_name);

// Runtime preset values (e.g. "sandstorm", "nightMode") used by instructions compiled from $preset operands.
// Stable pointer; defaults to 0 until set by runtime / mods.ini.
std::atomic<uint32_t>* patch_preset_slot(const char* patch_name, const char* preset_name);
void set_patch_preset(const char* patch_name, const char* preset_name, uint32_t value);
uint32_t patch_preset(const char* patch_name, const char* preset_name);

struct PatchDataWrite {
    uint32_t addr;
    uint32_t word;  // host-order u32, written big-endian to guest memory via ppc::st32
};

struct PatchPresetData {
    const char* preset;
    uint32_t addr;  // guest cave address of a .int/.uint $preset cell
    uint32_t default_val;
};

struct PatchLabel {
    const char* name;
    uint32_t addr;
};

struct PatchSiteInfo {
    uint32_t site_addr;
    uint32_t orig_word;
    uint32_t patched_word;
    uint32_t fn_entry;
    const char* fn_name;
    const char* variant_name;
    GuestFunction orig_fn;     // unpatched function body (sub_XXXXXXXX__base)
    GuestFunction variant_fn;  // patched variant (sub_XXXXXXXX__patch_<name>)
};

struct PatchSet {
    const char* name;
    uint32_t cave_base;
    uint32_t cave_size;
    const uint8_t* cave_bytes;
    const PatchDataWrite* data_writes;
    size_t data_write_count;
    const PatchPresetData* preset_data;
    size_t preset_data_count;
    const PatchLabel* labels;
    size_t label_count;
    const PatchSiteInfo* sites;
    size_t site_count;
};

// Generated in recomp/out/patches.cpp (empty when no patch sets are configured).
const PatchSet* find_patch_set(const char* name);
const PatchSet* const* all_patch_sets(size_t* count);

inline uint32_t find_patch_label(const PatchSet& ps, const char* name) {
    for (size_t i = 0; i < ps.label_count; ++i)
        if (std::strcmp(ps.labels[i].name, name) == 0) return ps.labels[i].addr;
    return 0;
}

}  // namespace mh3u::ppc
