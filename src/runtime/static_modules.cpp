#include "runtime/static_modules.h"

#include <winternl.h>

#include <intrin.h>

#include <atomic>

#include "runtime/modules.h"

namespace mlt::runtime {

namespace {

std::atomic<std::size_t> static_count{0};
std::atomic<std::uint64_t> start_seq{0};

// The parts of ntdll's loader data that winternl.h leaves out.
struct LoaderData {
    ULONG length;
    BOOLEAN initialized;
    void* ss_handle;
    LIST_ENTRY load_order;
    LIST_ENTRY memory_order;
    LIST_ENTRY init_order;
};
struct LoaderEntry {
    LIST_ENTRY load_order;
    LIST_ENTRY memory_order;
    LIST_ENTRY init_order;
    void* base;
};

// The loader detaches DLLs in the reverse order of this list.
bool has_started(HMODULE module) {
    const auto* const loader =
        reinterpret_cast<const LoaderData*>(NtCurrentTeb()->ProcessEnvironmentBlock->Ldr);
    for (const LIST_ENTRY* link = loader->init_order.Flink; link != &loader->init_order;
         link = link->Flink) {
        if (CONTAINING_RECORD(link, LoaderEntry, init_order)->base == module) {
            return true;
        }
    }
    return false;
}

template <class Matches>
std::size_t count_static_modules(Matches matches) {
    const std::size_t listed_count = module_list().size();
    std::size_t count = 0;
    for (std::size_t index = 0; index < listed_count; ++index) {
        const core::ModuleEntry& entry = module_list().at(index);
        count += entry.has_static_crt && matches(entry) ? 1 : 0;
    }
    return count;
}

}  // namespace

void note_static_module(core::ModuleEntry& entry) {
    entry.outlives_mlt = !entry.is_exe && has_started(reinterpret_cast<HMODULE>(entry.base));
    entry.has_static_crt = true;
    ++static_count;
}

std::size_t static_module_count() { return static_count; }

core::ModuleEntry* find_static_module(const void* address) {
    const std::size_t listed_count = module_list().size();
    for (std::size_t index = 0; index < listed_count; ++index) {
        core::ModuleEntry& entry = module_list().at(index);
        if (entry.has_static_crt &&
            reinterpret_cast<std::uintptr_t>(address) - entry.base < entry.size) {
            return &entry;
        }
    }
    return nullptr;
}

std::size_t unhooked_static_module_count() {
    return count_static_modules([](const core::ModuleEntry& entry) { return !entry.is_hooked; });
}

bool is_static_dll_loaded() {
    return count_static_modules([](const core::ModuleEntry& entry) {
               return entry.is_hooked && !entry.is_exe && is_module_loaded(entry);
           }) != 0;
}

void mark_constructors_start() { start_seq = __rdtsc(); }

std::uint64_t constructors_start() { return start_seq; }

}  // namespace mlt::runtime
