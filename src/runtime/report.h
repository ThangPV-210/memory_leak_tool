#pragma once

#include <string_view>

#include "core/error_log.h"

namespace mlt::runtime {

// Writes straight to the stderr handle; safe under the loader lock.
void write_stderr(std::string_view text);
// One line without symbols, written while the bad call is still running.
void write_error_notice(const core::MemoryError& error);
// Prints live blocks grouped by stack with source lines; never call under the loader lock.
void write_report();
// Loads what the exit report needs from DbgHelp, before exit takes the CRT's exit lock.
void prepare_exit_symbols();
// Runs once from the exe's lifetime object; defers printing while user DLL destructors are pending.
void write_exit_report();
// DLL_PROCESS_DETACH fallback when the exit report never ran: module+0xOFFSET frames, no DbgHelp.
void write_fallback_report();
// Called under the loader lock before each hooked DLL runs its destructors.
void on_dll_destructors_starting();
// Called under the loader lock once the last pending user DLL has run its destructors.
void on_dll_destructors_done();

}  // namespace mlt::runtime
