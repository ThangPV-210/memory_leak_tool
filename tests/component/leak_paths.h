#pragma once

#include <cstdlib>

namespace mlt::test {

// 4096 call paths make a report of more than 1 MiB.
constexpr int leak_path_length = 12;
constexpr unsigned leak_path_count = 1u << leak_path_length;

inline void* volatile path_block = nullptr;
inline volatile unsigned odd_steps = 0;
inline volatile unsigned even_steps = 0;

// Every path returns through its own mix of the two calls, so it leaks from its own stack.
__declspec(noinline) inline void leak_at_path(int steps_left, unsigned path) {
    if (steps_left == 0) {
        path_block = std::malloc(8);
    } else if (path % 2 != 0) {
        leak_at_path(steps_left - 1, path / 2);
        odd_steps = odd_steps + 1;
    } else {
        leak_at_path(steps_left - 1, path / 2);
        even_steps = even_steps + 1;
    }
}

inline void leak_at_every_path() {
    for (unsigned path = 0; path < leak_path_count; ++path) {
        leak_at_path(leak_path_length, path);
    }
}

}  // namespace mlt::test
