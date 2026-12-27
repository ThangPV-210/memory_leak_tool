#pragma once

#include <intrin.h>

namespace mlt::core {

// False on the last thread of a process when Windows freed its thread_locals before it found out
// that no other thread is left. That thread then runs the exit, where reading one would crash.
inline bool has_thread_locals() {
    constexpr unsigned long tls_pointer_offset = 0x58;
    return __readgsqword(tls_pointer_offset) != 0;
}

}  // namespace mlt::core
