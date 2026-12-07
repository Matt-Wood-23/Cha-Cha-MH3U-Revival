// Generic runtime manager for compiled Cemu patch sets (recomp/include/patch_set.h).
// Commits the patch set's guest codecave, applies/restores static .data/.rodata writes, updates
// runtime $preset values (both cave data cells and compiled instruction immediates), and handles
// boot static-constructor hooks so a patch set can be switched cleanly on/off at the title screen.
#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "guest_memory.h"
#include "patch_set.h"

namespace mh3u::game {

class PatchRuntime {
public:
    PatchRuntime() = default;
    PatchRuntime(const PatchRuntime&) = delete;
    PatchRuntime& operator=(const PatchRuntime&) = delete;

    // Commits the codecave in guest memory, initializes cave bytes, and snapshots original static data words.
    bool init(const ppc::PatchSet* ps, core::GuestMemory& mem);

    // Sets a runtime $preset value (updates both atomic instruction-immediate slot and any cave data cells).
    void set_preset(const std::string& preset, uint32_t value);

    // Hooks a boot static constructor (e.g. 0x0222B6F8 -> _llNpcFix) so that:
    //   1. at boot, the unpatched ctor runs first and the post-ctor vanilla bytes of `table_label`'s
    //      zero-terminated (addr, word) table plus `extra_save_addrs` are snapshotted;
    //   2. if the patch set is active at boot, `fix_label` runs immediately after snapshotting;
    //   3. toggling ON later runs `fix_label` via call_indirect; toggling OFF restores the snapshot.
    bool register_post_ctor(uint32_t ctor_addr, const char* fix_label, const char* table_label,
                            std::vector<uint32_t> extra_save_addrs);

    // Switches the patch set on or off. Safe to call before or after boot constructors run.
    void set_active(bool on);
    bool active() const;
    bool initialized() const { return ps_ != nullptr && base_ != nullptr; }
    const ppc::PatchSet* patch_set() const { return ps_; }

    // For offline tests: snapshots post-ctor vanilla words without executing the full game constructor.
    void capture_post_ctor_snapshots();

private:
    struct PostCtor {
        uint32_t ctor_addr = 0;
        ppc::GuestFunction orig_fn = nullptr;
        uint32_t fix_addr = 0;
        uint32_t table_addr = 0;
        std::vector<uint32_t> extra_save_addrs;
        std::vector<std::pair<uint32_t, uint32_t>> saved_words;
        bool done = false;
    };

    void write_presets_locked();
    void snapshot_post_ctor_locked(PostCtor& pc);
    void run_post_ctor_fix_locked(const PostCtor& pc);
    void on_post_ctor(uint32_t ctor_addr, ppc::Context& ctx, uint8_t* base);

    mutable std::mutex m_;
    const ppc::PatchSet* ps_ = nullptr;
    uint8_t* base_ = nullptr;
    bool active_ = false;
    std::vector<uint32_t> orig_data_;
    std::map<std::string, uint32_t> presets_;
    std::vector<PostCtor> post_ctors_;
};

}  // namespace mh3u::game
