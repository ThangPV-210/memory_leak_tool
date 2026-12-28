#include "runtime/modules.h"

#include <atomic>

#include "runtime/module_identity.h"
#include "runtime/registry.h"

// Only a test build of mlt.dll sets a lower one.
#ifndef MLT_MODULE_LIMIT
#define MLT_MODULE_LIMIT core::max_listed_modules
#endif

namespace mlt::runtime {

namespace {

core::ModuleList modules;
// Taken by the writers of the list. Its owner calls nothing that may need the loader.
SRWLOCK modules_lock = SRWLOCK_INIT;
std::atomic<std::size_t> hooked_count{0};
std::atomic<std::size_t> untracked_static_count{0};
std::atomic<std::size_t> unlisted_count{0};

template <class Matches>
std::size_t count_modules(Matches matches) {
    const std::size_t listed_count = modules.size();
    std::size_t count = 0;
    for (std::size_t index = 0; index < listed_count; ++index) {
        count += matches(modules.at(index)) ? 1 : 0;
    }
    return count;
}

bool is_still_pending(core::ModuleEntry& entry) {
    if (!entry.is_pending) {
        return false;
    }
    // A DLL unloaded without calling the hook must not hold the exit report back.
    if (!is_module_present(entry)) {
        entry.is_pending = false;
    }
    return entry.is_pending.load();
}

}  // namespace

bool is_module_present(const core::ModuleEntry& entry) {
    const auto base = reinterpret_cast<HMODULE>(entry.identity.base);
    HMODULE module = nullptr;
    const DWORD flags =
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    return GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(base), &module) && module == base;
}

void init_modules() { modules.init(heap_allocator(), MLT_MODULE_LIMIT); }

const core::ModuleList& module_list() { return modules; }

core::ModuleEntry* add_module(HMODULE module, std::string_view path, bool is_late) {
    const core::ModuleIdentity identity =
        read_module_identity(reinterpret_cast<const unsigned char*>(module));
    AcquireSRWLockExclusive(&modules_lock);
    core::ModuleEntry* const entry = modules.add(identity, path, is_late);
    ReleaseSRWLockExclusive(&modules_lock);
    return entry;
}

void mark_module_unloaded(HMODULE module) {
    AcquireSRWLockExclusive(&modules_lock);
    modules.mark_unloaded(reinterpret_cast<std::uintptr_t>(module));
    ReleaseSRWLockExclusive(&modules_lock);
}

void note_hooked_module(core::ModuleEntry* entry) {
    if (entry == nullptr || !entry->is_hooked.exchange(true)) {
        ++hooked_count;
    }
}

std::size_t hooked_module_count() { return hooked_count; }

void note_untracked_dll(core::ModuleEntry* entry) {
    if (entry == nullptr) {
        ++unlisted_count;
        return;
    }
    // It may have been tracked before it was unloaded and came back.
    entry->outlives_mlt = false;
    if (!entry->is_untracked.exchange(true)) {
        ++untracked_static_count;
    }
}

std::size_t untracked_static_dll_count() { return untracked_static_count; }

std::size_t unlisted_dll_count() { return unlisted_count; }

std::size_t pending_dll_count() { return count_modules(&is_still_pending); }

std::size_t pending_start_dll_count() {
    return count_modules(
        [](core::ModuleEntry& entry) { return !entry.is_late && is_still_pending(entry); });
}

bool finish_pending_dll(const void* address) {
    core::ModuleEntry* const entry = modules.find_loaded(reinterpret_cast<std::uintptr_t>(address));
    return entry != nullptr && entry->is_pending.exchange(false);
}

}  // namespace mlt::runtime
