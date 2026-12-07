#include "patch_runtime.h"

#include <cstdio>
#include <cstring>

namespace mh3u::game {
namespace {

// Static registry mapping hooked boot ctor addresses -> owning PatchRuntime instance.
// Small fixed slot count (one template trampoline per slot) so C-style GuestFunction pointers work.
struct CtorBinding {
    uint32_t ctor_addr = 0;
    PatchRuntime* owner = nullptr;
    void (*fn)(PatchRuntime*, uint32_t, ppc::Context&, uint8_t*) = nullptr;
};

constexpr size_t kMaxCtorSlots = 8;
CtorBinding g_ctor_slots[kMaxCtorSlots];

template <size_t I>
PPC_FUNC(ctor_trampoline) {
    const CtorBinding& b = g_ctor_slots[I];
    if (b.owner && b.fn) b.fn(b.owner, b.ctor_addr, ctx, base);
}

constexpr ppc::GuestFunction kCtorTrampolines[kMaxCtorSlots] = {
    &ctor_trampoline<0>, &ctor_trampoline<1>, &ctor_trampoline<2>, &ctor_trampoline<3>,
    &ctor_trampoline<4>, &ctor_trampoline<5>, &ctor_trampoline<6>, &ctor_trampoline<7>,
};

}  // namespace

bool PatchRuntime::init(const ppc::PatchSet* ps, core::GuestMemory& mem) {
    std::lock_guard g(m_);
    if (!ps) return false;
    if (ps->cave_size > 0) {
        if (!mem.commit(ps->cave_base, ps->cave_size)) {
            std::fprintf(stderr, "patch '%s': cannot commit codecave at 0x%08X (%u bytes)\n",
                         ps->name, ps->cave_base, ps->cave_size);
            return false;
        }
        std::memcpy(mem.base() + ps->cave_base, ps->cave_bytes, ps->cave_size);
    }
    ps_ = ps;
    base_ = mem.base();
    active_ = false;
    orig_data_.clear();
    orig_data_.reserve(ps->data_write_count);
    for (size_t i = 0; i < ps->data_write_count; ++i)
        orig_data_.push_back(ppc::ld32(base_, ps->data_writes[i].addr));

    presets_.clear();
    for (size_t i = 0; i < ps->preset_data_count; ++i) {
        const ppc::PatchPresetData& pd = ps->preset_data[i];
        presets_[pd.preset] = pd.default_val;
        ppc::set_patch_preset(ps->name, pd.preset, pd.default_val);
    }
    return true;
}

void PatchRuntime::set_preset(const std::string& preset, uint32_t value) {
    std::lock_guard g(m_);
    presets_[preset] = value;
    if (!ps_) return;
    ppc::set_patch_preset(ps_->name, preset.c_str(), value);
    if (base_) {
        for (size_t i = 0; i < ps_->preset_data_count; ++i) {
            const ppc::PatchPresetData& pd = ps_->preset_data[i];
            if (preset == pd.preset) ppc::st32(base_, pd.addr, value);
        }
    }
}

void PatchRuntime::write_presets_locked() {
    if (!ps_ || !base_) return;
    for (const auto& [k, v] : presets_) ppc::set_patch_preset(ps_->name, k.c_str(), v);
    for (size_t i = 0; i < ps_->preset_data_count; ++i) {
        const ppc::PatchPresetData& pd = ps_->preset_data[i];
        const auto it = presets_.find(pd.preset);
        const uint32_t v = it == presets_.end() ? pd.default_val : it->second;
        ppc::st32(base_, pd.addr, v);
    }
}

void PatchRuntime::snapshot_post_ctor_locked(PostCtor& pc) {
    if (pc.done || !ps_ || !base_) return;
    pc.saved_words.clear();
    if (pc.table_addr >= ps_->cave_base && pc.table_addr + 4 <= ps_->cave_base + ps_->cave_size) {
        // Read the zero-terminated (addr, word) table directly from the pristine cave_bytes image.
        size_t off = static_cast<size_t>(pc.table_addr - ps_->cave_base);
        while (off + 8 <= ps_->cave_size) {
            const uint32_t a = (uint32_t{ps_->cave_bytes[off]} << 24) | (uint32_t{ps_->cave_bytes[off + 1]} << 16) |
                               (uint32_t{ps_->cave_bytes[off + 2]} << 8) | uint32_t{ps_->cave_bytes[off + 3]};
            if (a == 0) break;
            pc.saved_words.emplace_back(a, ppc::ld32(base_, a));
            off += 8;
        }
    }
    for (uint32_t a : pc.extra_save_addrs) pc.saved_words.emplace_back(a, ppc::ld32(base_, a));
    pc.done = true;
}

void PatchRuntime::run_post_ctor_fix_locked(const PostCtor& pc) {
    if (!pc.fix_addr || !base_) return;
    ppc::Context tmp{};
    ppc::call_indirect(tmp, base_, pc.fix_addr);
}

void PatchRuntime::on_post_ctor(uint32_t ctor_addr, ppc::Context& ctx, uint8_t* base) {
    ppc::GuestFunction orig = nullptr;
    {
        std::lock_guard g(m_);
        for (const PostCtor& pc : post_ctors_)
            if (pc.ctor_addr == ctor_addr) {
                orig = pc.orig_fn;
                break;
            }
    }
    // Always run the unpatched constructor first so vanilla post-ctor data exists for snapshotting.
    if (orig) orig(ctx, base);
    std::lock_guard g(m_);
    for (PostCtor& pc : post_ctors_) {
        if (pc.ctor_addr != ctor_addr) continue;
        snapshot_post_ctor_locked(pc);
        if (active_) run_post_ctor_fix_locked(pc);
        break;
    }
}

bool PatchRuntime::register_post_ctor(uint32_t ctor_addr, const char* fix_label, const char* table_label,
                                      std::vector<uint32_t> extra_save_addrs) {
    std::lock_guard g(m_);
    if (!ps_) return false;
    ppc::GuestFunction orig = nullptr;
    for (size_t i = 0; i < ps_->site_count; ++i) {
        if (ps_->sites[i].fn_entry == ctor_addr) {
            orig = ps_->sites[i].orig_fn;
            break;
        }
    }
    const uint32_t fix_addr = fix_label ? ppc::find_patch_label(*ps_, fix_label) : 0u;
    const uint32_t table_addr = table_label ? ppc::find_patch_label(*ps_, table_label) : 0u;
    if (!orig || !fix_addr) {
        std::fprintf(stderr, "patch '%s': cannot bind post-ctor 0x%08X -> %s\n",
                     ps_->name, ctor_addr, fix_label ? fix_label : "(null)");
        return false;
    }

    size_t slot = kMaxCtorSlots;
    for (size_t i = 0; i < kMaxCtorSlots; ++i) {
        if (g_ctor_slots[i].ctor_addr == 0 || g_ctor_slots[i].ctor_addr == ctor_addr) {
            slot = i;
            break;
        }
    }
    if (slot == kMaxCtorSlots) {
        std::fprintf(stderr, "patch '%s': out of post-ctor hook slots\n", ps_->name);
        return false;
    }

    PostCtor pc;
    pc.ctor_addr = ctor_addr;
    pc.orig_fn = orig;
    pc.fix_addr = fix_addr;
    pc.table_addr = table_addr;
    pc.extra_save_addrs = std::move(extra_save_addrs);
    post_ctors_.push_back(std::move(pc));

    g_ctor_slots[slot] = {ctor_addr, this, [](PatchRuntime* r, uint32_t a, ppc::Context& c, uint8_t* b) {
                              r->on_post_ctor(a, c, b);
                          }};
    ppc::set_override(ctor_addr, kCtorTrampolines[slot]);
    return true;
}

void PatchRuntime::capture_post_ctor_snapshots() {
    std::lock_guard g(m_);
    for (PostCtor& pc : post_ctors_) snapshot_post_ctor_locked(pc);
}

void PatchRuntime::set_active(bool on) {
    std::lock_guard g(m_);
    if (!ps_ || !base_) return;
    if (on == active_) {
        if (on) write_presets_locked();
        return;
    }
    if (on) {
        if (ps_->cave_size > 0) std::memcpy(base_ + ps_->cave_base, ps_->cave_bytes, ps_->cave_size);
        write_presets_locked();
        for (size_t i = 0; i < ps_->data_write_count; ++i)
            ppc::st32(base_, ps_->data_writes[i].addr, ps_->data_writes[i].word);
        for (const PostCtor& pc : post_ctors_)
            if (pc.done) run_post_ctor_fix_locked(pc);
        active_ = true;
        ppc::set_patch_enabled(ps_->name, true);
    } else {
        active_ = false;
        ppc::set_patch_enabled(ps_->name, false);
        for (size_t i = ps_->data_write_count; i-- > 0;)
            ppc::st32(base_, ps_->data_writes[i].addr, orig_data_[i]);
        for (const PostCtor& pc : post_ctors_) {
            if (!pc.done) continue;
            for (size_t i = pc.saved_words.size(); i-- > 0;)
                ppc::st32(base_, pc.saved_words[i].first, pc.saved_words[i].second);
        }
        if (ps_->cave_size > 0) std::memcpy(base_ + ps_->cave_base, ps_->cave_bytes, ps_->cave_size);
        write_presets_locked();
    }
}

bool PatchRuntime::active() const {
    std::lock_guard g(m_);
    return active_;
}

}  // namespace mh3u::game
