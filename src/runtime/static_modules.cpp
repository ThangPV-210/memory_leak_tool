#include "runtime/static_modules.h"

#include <winternl.h>

#include <intrin.h>

#include <atomic>

#include "runtime/modules.h"

namespace mlt::runtime {

namespace {

// Linked through next_static; entries are only added.
std::atomic<core::ModuleEntry*> static_modules{nullptr};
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

template <class Matches>
std::size_t count_static_modules(Matches matches) {
    std::size_t count = 0;
    for (const core::ModuleEntry* entry = static_modules; entry != nullptr;
         entry = entry->next_static) {
        count += matches(*entry) ? 1 : 0;
    }
    return count;
}

}  // namespace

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

void add_static_module(core::ModuleEntry& entry) {
    entry.next_static = static_modules;
    static_modules = &entry;
    ++static_count;
}

std::size_t static_module_count() { return static_count; }

core::ModuleEntry* find_static_module(const void* address) {
    for (core::ModuleEntry* entry = static_modules; entry != nullptr; entry = entry->next_static) {
        if (reinterpret_cast<std::uintptr_t>(address) - entry->base < entry->size) {
            return entry;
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
