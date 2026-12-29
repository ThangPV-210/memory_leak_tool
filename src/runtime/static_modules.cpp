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

// The loader detaches DLLs in the reverse order of this list.
bool has_started(std::uintptr_t base) {
    const auto* const loader =
        reinterpret_cast<const LoaderData*>(NtCurrentTeb()->ProcessEnvironmentBlock->Ldr);
    for (const LIST_ENTRY* link = loader->init_order.Flink; link != &loader->init_order;
         link = link->Flink) {
        if (reinterpret_cast<std::uintptr_t>(
                CONTAINING_RECORD(link, LoaderEntry, init_order)->base) == base) {
            return true;
        }
    }
    return false;
}

template <class Matches>
std::size_t count_static_modules(Matches matches) {
    std::size_t count = 0;
    for (const core::ModuleEntry* entry = static_modules; entry != nullptr;
         entry = entry->next_static) {
        count += matches(*entry) ? 1 : 0;
    }
    return count;
}

bool is_loaded_dll(const core::ModuleEntry& entry) {
    return entry.is_hooked && !entry.is_exe && entry.is_loaded && is_module_present(entry);
}

}  // namespace

void note_static_module(core::ModuleEntry& entry) {
    entry.outlives_mlt = !entry.is_exe && has_started(entry.identity.base);
    if (entry.has_static_crt.exchange(true)) {
        return;
    }
    core::ModuleEntry* first = static_modules;
    do {
        entry.next_static = first;
    } while (!static_modules.compare_exchange_weak(first, &entry));
    ++static_count;
}

std::size_t static_module_count() { return static_count; }

bool is_in_module(const void* frame, const core::ModuleEntry& entry) {
    return core::address_of(frame) - entry.identity.base < entry.identity.size &&
           entry.generation == core::generation_of(frame);
}

core::ModuleEntry* find_static_module(const void* frame) {
    for (core::ModuleEntry* entry = static_modules; entry != nullptr; entry = entry->next_static) {
        if (is_in_module(frame, *entry)) {
            return entry;
        }
    }
    return nullptr;
}

std::size_t unhooked_static_module_count() {
    return count_static_modules([](const core::ModuleEntry& entry) { return !entry.is_hooked; });
}

std::size_t loaded_static_dll_count() { return count_static_modules(&is_loaded_dll); }

std::size_t loaded_static_start_dll_count() {
    return count_static_modules(
        [](const core::ModuleEntry& entry) { return !entry.is_late && is_loaded_dll(entry); });
}

void mark_constructors_start() { start_seq = __rdtsc(); }

std::uint64_t constructors_start() { return start_seq; }

}  // namespace mlt::runtime
