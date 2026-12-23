#pragma once

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mlt::runtime {

// A user module that links the CRT statically (/MT, /MTd).
struct StaticModule {
    std::uintptr_t base;
    std::uintptr_t size;
    // A copy, as the module may be unloaded.
    std::string_view path;
    bool is_exe;
    // Its HeapAlloc is hooked, which its malloc and new go through.
    bool is_hooked;
    // It detaches after mlt.dll, so its global destructors run after the exit report.
    bool outlives_mlt;
    // One of its blocks has the header of the debug heap.
    std::atomic<bool> has_debug_heap;
    // Set by a report with symbols, for a later one that must not call DbgHelp.
    std::atomic<bool> has_pdb;
};

// Runs under the loader lock, for one module at a time.
void add_static_module(HMODULE module, bool is_hooked);
std::size_t static_module_count();
StaticModule& static_module(std::size_t index);
// Null when no such module holds the address.
StaticModule* find_static_module(const void* address);

std::size_t unhooked_static_module_count();
// Hooked ones other than the exe whose global destructors have not run yet.
bool is_static_dll_loaded();

// Called right before the global constructors of the exe run.
void mark_constructors_start();
// Blocks with an older sequence number come from the startup code of the exe's CRT.
std::uint64_t constructors_start();

}  // namespace mlt::runtime
