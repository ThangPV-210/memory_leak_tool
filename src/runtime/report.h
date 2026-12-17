#pragma once

#include <string_view>

namespace mlt::runtime {

// Writes straight to the stderr handle; safe under the loader lock.
void write_stderr(std::string_view text);
// Prints live blocks grouped by stack with source lines; never call under the loader lock.
void write_report();
// Runs write_report once, from the exe's lifetime object after the user's globals are gone.
void write_exit_report();
// DLL_PROCESS_DETACH fallback when the exit report never ran: module+0xOFFSET frames, no DbgHelp.
void write_fallback_report();

}  // namespace mlt::runtime
