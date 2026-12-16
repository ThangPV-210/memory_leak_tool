#pragma once

#include <crtdbg.h>

#include <cstddef>
#include <cstdio>

#include <mlt/mlt.h>

namespace mlt::test {

// Everything goes to stderr, unbuffered, so it interleaves with the mlt report in order.
inline int failure_count = 0;
inline void* volatile kept_block = nullptr;

inline void check(bool passed, const char* what) {
    if (!passed) {
        std::fprintf(stderr, "SCENARIO FAIL: %s\n", what);
        ++failure_count;
    }
}

// Stores the block in a volatile global so the optimizer cannot drop the allocation.
inline void keep(void* block) { kept_block = block; }

// Debug CRT count of the blocks _CrtDumpMemoryLeaks would print; no-op in Release.
inline void check_crt_leaks(std::size_t expected_blocks, std::size_t expected_bytes) {
#ifdef _DEBUG
    _CrtMemState state{};
    _CrtMemCheckpoint(&state);
    const std::size_t blocks = state.lCounts[_NORMAL_BLOCK] + state.lCounts[_CLIENT_BLOCK];
    const std::size_t bytes = state.lSizes[_NORMAL_BLOCK] + state.lSizes[_CLIENT_BLOCK];
    std::fprintf(stderr, "crt: %zu blocks, %zu bytes\n", blocks, bytes);
    check(blocks == expected_blocks, "crt block count");
    check(bytes == expected_bytes, "crt byte count");
#else
    static_cast<void>(expected_blocks);
    static_cast<void>(expected_bytes);
#endif
}

inline int finish() {
    if (failure_count == 0) {
        std::fprintf(stderr, "SCENARIO OK\n");
    }
    return failure_count == 0 ? 0 : 1;
}

}  // namespace mlt::test
