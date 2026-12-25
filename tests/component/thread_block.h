#pragma once

#include <windows.h>

#include <cstdlib>

namespace mlt::test {

// For a thread_local: every thread allocates one as it starts, also the thread for mlt_watch.
struct ThreadBlock {
    ThreadBlock() : block(std::malloc(77)) {}
    ~ThreadBlock() {
        // The report must come before the free if it does not wait for it.
        Sleep(20);
        std::free(block);
    }

    void* block;
};

}  // namespace mlt::test
