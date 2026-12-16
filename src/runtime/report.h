#pragma once

#include <string_view>

namespace mlt::runtime {

// Writes straight to the stderr handle; safe under the loader lock.
void write_stderr(std::string_view text);

}  // namespace mlt::runtime
