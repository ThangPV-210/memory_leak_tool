#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "lock_holder.h"
#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_fill_blocks();

namespace {

// 4096 call paths make a report of more than 1 MiB.
constexpr int path_length = 12;
constexpr unsigned path_count = 1u << path_length;

volatile unsigned odd_steps = 0;
volatile unsigned even_steps = 0;

// Every path returns through its own mix of the two calls, so it leaks from its own stack.
__declspec(noinline) void leak_at_path(int steps_left, unsigned path) {
    if (steps_left == 0) {
        mlt::test::keep(std::malloc(8));
    } else if (path % 2 != 0) {
        leak_at_path(steps_left - 1, path / 2);
        odd_steps = odd_steps + 1;
    } else {
        leak_at_path(steps_left - 1, path / 2);
        even_steps = even_steps + 1;
    }
}

// Built before the mlt lifetime object, so destroyed past the exit point with the threads alive.
struct OrphanLock {
    ~OrphanLock() {
        if (mlt::test::worker != nullptr) {
            mlt::test::check(mlt::test::suspend_lock_holder(),
                             "worker caught holding the mlt lock");
        }
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
OrphanLock orphan_lock;

}  // namespace

int main(int argc, char** argv) {
    mlt::test::want_shard_lock = argc > 1 && std::strcmp(argv[1], "shard") == 0;
    const bool wants_large_report = argc > 1 && std::strcmp(argv[1], "large_report") == 0;
    for (unsigned path = 0; wants_large_report && path < path_count; ++path) {
        leak_at_path(path_length, path);
    }
    plugin_fill_blocks();
    mlt::test::keep(std::malloc(24));
    mlt::test::start_lock_workers();
    return 0;
}
