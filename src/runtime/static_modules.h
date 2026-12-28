#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>

#include "core/module_list.h"

namespace mlt::runtime {

// Notes that a module of the list links the CRT statically (/MT, /MTd). Runs under the loader lock.
void note_static_module(core::ModuleEntry& entry);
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
