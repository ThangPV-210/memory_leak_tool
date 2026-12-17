#pragma once

#include <string_view>

namespace mlt::runtime {

// Writes straight to the stderr handle; safe under the loader lock.
void write_stderr(std::string_view text);
// Prints live blocks grouped by stack, frames as module+0xOFFSET.
void write_raw_report();

}  // namespace mlt::runtime
