#include "runtime/modules.h"

#include <cstdint>

#include "runtime/registry.h"

// Only a test build of mlt.dll sets another one.
#ifndef MLT_FIRST_MODULE_CAPACITY
#define MLT_FIRST_MODULE_CAPACITY 512
#endif

namespace mlt::runtime {

namespace {

core::ModuleList modules;

HMODULE module_at(const void* address) {
    HMODULE module = nullptr;
    const DWORD flags =
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    return GetModuleHandleExW(flags, static_cast<LPCWSTR>(address), &module) ? module : nullptr;
}

}  // namespace

bool init_modules(LoadedModules& loaded) {
    modules.init(heap_allocator());
    return loaded.reserve(heap_allocator(), MLT_FIRST_MODULE_CAPACITY) &&
           modules.reserve(loaded.capacity());
}

const core::ModuleList& module_list() { return modules; }

core::ModuleEntry& add_module(HMODULE module, std::string_view path,
                              const core::ModuleFlags& flags) {
    const auto* const base = reinterpret_cast<const unsigned char*>(module);
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    return *modules.add(reinterpret_cast<std::uintptr_t>(base), headers->OptionalHeader.SizeOfImage,
                        path, flags);
}

bool is_module_loaded(const core::ModuleEntry& entry) {
    const auto module = reinterpret_cast<HMODULE>(entry.base);
    return module_at(module) == module;
}

std::size_t pending_dll_count() {
    const std::size_t listed_count = modules.size();
    std::size_t count = 0;
    for (std::size_t index = 0; index < listed_count; ++index) {
        core::ModuleEntry& entry = modules.at(index);
        // A DLL unloaded without calling the hook must not hold the exit report back.
        if (entry.is_pending && !is_module_loaded(entry)) {
            entry.is_pending = false;
        }
        count += entry.is_pending ? 1 : 0;
    }
    return count;
}

bool finish_pending_dll(const void* address) {
    const auto base = reinterpret_cast<std::uintptr_t>(module_at(address));
    const std::size_t listed_count = modules.size();
    bool was_pending = false;
    for (std::size_t index = 0; index < listed_count; ++index) {
        core::ModuleEntry& entry = modules.at(index);
        if (entry.base == base) {
            was_pending = entry.is_pending.exchange(false) || was_pending;
        }
    }
    // Counted after the own flag is cleared, so of two DLLs that finish at once one is the last.
    std::size_t left_count = 0;
    for (std::size_t index = 0; index < listed_count; ++index) {
        left_count += modules.at(index).is_pending ? 1 : 0;
    }
    return was_pending && left_count == 0;
}

}  // namespace mlt::runtime
