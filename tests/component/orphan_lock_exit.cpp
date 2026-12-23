#include <windows.h>

#include <psapi.h>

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

bool ends_now = false;
bool has_little_memory = false;

// Leaves this process room for the report itself, but not for a copy of it in memory.
void limit_memory() {
    constexpr SIZE_T spare_bytes = 1024 * 1024;
    PROCESS_MEMORY_COUNTERS_EX counters{};
    K32GetProcessMemoryInfo(GetCurrentProcess(),
                            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                            sizeof(counters));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY;
    limits.ProcessMemoryLimit = counters.PrivateUsage + spare_bytes;
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    mlt::test::check(AssignProcessToJobObject(job, GetCurrentProcess()) != FALSE, "memory limited");
}

// Built before the mlt lifetime object, so destroyed past the exit point with the threads alive.
struct OrphanLock {
    ~OrphanLock() {
        if (mlt::test::worker != nullptr && !ends_now) {
            mlt::test::check(mlt::test::suspend_lock_holder(),
                             "worker caught holding the mlt lock");
        }
        if (has_little_memory) {
            limit_memory();
        }
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
OrphanLock orphan_lock;

}  // namespace

int main(int argc, char** argv) {
    mlt::test::want_shard_lock = argc > 1 && std::strcmp(argv[1], "shard") == 0;
    // The late report has no size limit, unlike the snapshot.
    const bool wants_late_report = argc > 1 && std::strcmp(argv[1], "large_late_report") == 0;
    has_little_memory = argc > 1 && std::strcmp(argv[1], "little_memory") == 0;
    const bool wants_large_report = wants_late_report || has_little_memory ||
                                    (argc > 1 && std::strcmp(argv[1], "large_report") == 0);
    for (unsigned path = 0; wants_large_report && path < path_count; ++path) {
        leak_at_path(path_length, path);
    }
    plugin_fill_blocks();
    mlt::test::keep(std::malloc(24));
    if (wants_late_report || has_little_memory) {
        return 0;
    }
    mlt::test::start_lock_workers();
    ends_now = argc > 2 && std::strcmp(argv[2], "_exit") == 0;
    if (ends_now) {
        mlt::test::check(mlt::test::suspend_lock_holder(), "worker caught holding the mlt lock");
        _exit(0);
    }
    return 0;
}
