#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>

#include "core/module_list.h"

namespace mlt::runtime {

// True for a DLL that started before mlt.dll, so it detaches after it. Needs the loader lock.
bool has_started(HMODULE module);
// Keeps the modules that link the CRT statically (/MT, /MTd) apart, since each block looks for its
// own among them. For one thread at a time.
void add_static_module(core::ModuleEntry& entry);
std::size_t static_module_count();
// Null when no such module holds the address.
core::ModuleEntry* find_static_module(const void* address);

std::size_t unhooked_static_module_count();
// Hooked ones other than the exe whose global destructors have not run yet.
bool is_static_dll_loaded();

// Called right before the global constructors of the exe run.
void mark_constructors_start();
// Blocks with an older sequence number come from the startup code of the exe's CRT.
std::uint64_t constructors_start();

}  // namespace mlt::runtime
