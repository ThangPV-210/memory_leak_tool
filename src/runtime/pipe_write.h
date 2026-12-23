#pragma once

#include <windows.h>

#include <string_view>

namespace mlt::runtime {

// Gives up once nobody has read from a full pipe for a second; returns whether all was written.
// Allocates nothing and takes no lock.
bool write_to_pipe(HANDLE pipe, std::string_view text);

}  // namespace mlt::runtime
