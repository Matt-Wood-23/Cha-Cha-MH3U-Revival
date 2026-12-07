// HLE import registry: name -> host implementation, and guest code address -> host implementation.
#include "patch_set.h"
#include "ppc_context.h"

#include <map>
#include <mutex>
#include <string>
#include <unordered_map>

namespace mh3u::ppc {
namespace {

std::mutex& lock() {
    static std::mutex m;
    return m;
}
std::unordered_map<std::string, GuestFunction>& by_name() {
    static std::unordered_map<std::string, GuestFunction> m;
    return m;
}
std::map<uint32_t, GuestFunction>& by_addr() {
    static std::map<uint32_t, GuestFunction> m;
    return m;
}

}  // namespace

void (*import_trace_hook)(const char*) = nullptr;

void register_import(const char* qualified_name, GuestFunction fn) {
    std::lock_guard g(lock());
    by_name()[qualified_name] = fn;
}

GuestFunction resolve_import(const char* qualified_name) {
    std::lock_guard g(lock());
    auto it = by_name().find(qualified_name);
    return it == by_name().end() ? nullptr : it->second;
}

void register_indirect(uint32_t guest_addr, GuestFunction fn) {
    std::lock_guard g(lock());
    by_addr()[guest_addr] = fn;
}

GuestFunction find_indirect(uint32_t guest_addr) {
    std::lock_guard g(lock());
    auto it = by_addr().find(guest_addr);
    return it == by_addr().end() ? nullptr : it->second;
}

}  // namespace mh3u::ppc

namespace mh3u::ppc {

GuestFunction* override_slot(uint32_t guest_addr) {
    static std::mutex m;
    static std::map<uint32_t, GuestFunction> slots;  // map nodes never move: the returned pointers stay valid
    std::lock_guard g(m);
    return &slots[guest_addr];
}

void set_override(uint32_t guest_addr, GuestFunction fn) { *override_slot(guest_addr) = fn; }

GuestFunction* hook_slot(uint32_t insn_addr) {
    static std::mutex m;
    static std::map<uint32_t, GuestFunction> slots;
    std::lock_guard g(m);
    return &slots[insn_addr];
}

void set_hook(uint32_t insn_addr, GuestFunction fn) { *hook_slot(insn_addr) = fn; }

std::atomic<bool>* patch_enabled_slot(const char* patch_name) {
    static std::mutex m;
    static std::map<std::string, std::atomic<bool>> slots;
    std::lock_guard g(m);
    return &slots[patch_name];
}

void set_patch_enabled(const char* patch_name, bool on) {
    patch_enabled_slot(patch_name)->store(on, std::memory_order_release);
}

bool patch_enabled(const char* patch_name) {
    return patch_enabled_slot(patch_name)->load(std::memory_order_acquire);
}

std::atomic<uint32_t>* patch_preset_slot(const char* patch_name, const char* preset_name) {
    static std::mutex m;
    static std::map<std::pair<std::string, std::string>, std::atomic<uint32_t>> slots;
    std::lock_guard g(m);
    return &slots[{patch_name, preset_name}];
}

void set_patch_preset(const char* patch_name, const char* preset_name, uint32_t value) {
    patch_preset_slot(patch_name, preset_name)->store(value, std::memory_order_release);
}

uint32_t patch_preset(const char* patch_name, const char* preset_name) {
    return patch_preset_slot(patch_name, preset_name)->load(std::memory_order_acquire);
}

}  // namespace mh3u::ppc
