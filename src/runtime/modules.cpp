#include "runtime/modules.h"

#include <atomic>

#include "runtime/module_identity.h"
#include "runtime/registry.h"

namespace mlt::runtime {

namespace {

core::ModuleList modules;
// Taken by the writers of the list. Its owner calls nothing that may need the loader.
SRWLOCK modules_lock = SRWLOCK_INIT;
std::atomic<std::size_t> hooked_count{0};

HMODULE module_at(const void* address) {
    HMODULE module = nullptr;
    const DWORD flags =
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    return GetModuleHandleExW(flags, static_cast<LPCWSTR>(address), &module) ? module : nullptr;
}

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
    const auto* const base = reinterpret_cast<const void*>(entry.identity.base);
    if (module_at(base) != base) {
        entry.is_pending = false;
    }
    return entry.is_pending.load();
}

}  // namespace

void init_modules() { modules.init(heap_allocator()); }

const core::ModuleList& module_list() { return modules; }

core::ModuleEntry* add_module(HMODULE module, std::string_view path) {
    const core::ModuleIdentity identity =
        read_module_identity(reinterpret_cast<const unsigned char*>(module));
    AcquireSRWLockExclusive(&modules_lock);
    core::ModuleEntry* const entry = modules.add(identity, path);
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

std::size_t static_crt_module_count() {
    return count_modules(
        [](const core::ModuleEntry& entry) { return entry.has_static_crt.load(); });
}

std::string_view static_crt_module_path(std::size_t index) {
    for (std::size_t position = 0; position < modules.size(); ++position) {
        const core::ModuleEntry& entry = modules.at(position);
        if (entry.has_static_crt && index-- == 0) {
            return entry.path;
        }
    }
    return {};
}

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
