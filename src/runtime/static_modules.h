#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>

#include "core/module_list.h"

namespace mlt::runtime {

// Notes that a user module links the CRT statically (/MT, /MTd). Runs under the loader lock.
void note_static_module(core::ModuleEntry& entry);
std::size_t static_module_count();
bool is_in_module(const void* frame, const core::ModuleEntry& entry);
// The module of a frame from a stack, loaded or not; null when it has no static CRT.
core::ModuleEntry* find_static_module(const void* frame);

std::size_t unhooked_static_module_count();
// Hooked ones other than the exe whose global destructors have not run yet.
std::size_t loaded_static_dll_count();
// The same without the DLLs loaded while the program ran.
std::size_t loaded_static_start_dll_count();

// Called right before the global constructors of the exe run.
void mark_constructors_start();
// Blocks with an older sequence number come from the startup code of the exe's CRT.
std::uint64_t constructors_start();

}  // namespace mlt::runtime
