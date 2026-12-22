#include <windows.h>

#include <psapi.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_fill_blocks();

namespace {

// Enough blocks to reach every registry shard.
constexpr int probe_block_count = 256;
constexpr DWORD blocked_timeout_ms = 300;
constexpr ULONGLONG search_timeout_ms = 20000;

bool want_shard_lock = false;
HANDLE worker = nullptr;
HANDLE worker_started = nullptr;
HANDLE probe_start = nullptr;
HANDLE frees_done = nullptr;
HANDLE mallocs_done = nullptr;
void* volatile probe_blocks[probe_block_count] = {};

DWORD WINAPI churn_blocks(void*) {
    SetEvent(worker_started);
    for (;;) {
        void* volatile block = std::malloc(16);
        std::free(block);
    }
}

// free takes only a shard lock; malloc takes the depot lock first.
DWORD WINAPI probe_locks(void*) {
    for (;;) {
        WaitForSingleObject(probe_start, INFINITE);
        for (void* volatile& block : probe_blocks) {
            std::free(block);
        }
        SetEvent(frees_done);
        for (void* volatile& block : probe_blocks) {
            block = std::malloc(16);
        }
        SetEvent(mallocs_done);
    }
}

bool is_blocked(HANDLE done) {
    return WaitForSingleObject(done, blocked_timeout_ms) != WAIT_OBJECT_0;
}

// Suspends the worker; a thread stopped in mlt.dll code holds no CRT or Windows lock.
bool suspend_inside(const MODULEINFO& mlt) {
    SuspendThread(worker);
    CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL;
    // Also waits until the suspension has taken effect.
    GetThreadContext(worker, &context);
    const auto base = reinterpret_cast<std::uintptr_t>(mlt.lpBaseOfDll);
    if (context.Rip >= base && context.Rip < base + mlt.SizeOfImage) {
        return true;
    }
    ResumeThread(worker);
    return false;
}

// Leaves the worker suspended while it holds the wanted mlt lock.
bool suspend_lock_holder() {
    MODULEINFO mlt{};
    K32GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(L"mlt.dll"), &mlt, sizeof(mlt));
    // The first round waits until the exit gate lets the probe through.
    SetEvent(probe_start);
    WaitForSingleObject(frees_done, INFINITE);
    WaitForSingleObject(mallocs_done, INFINITE);
    const ULONGLONG deadline = GetTickCount64() + search_timeout_ms;
    while (GetTickCount64() < deadline) {
        if (!suspend_inside(mlt)) {
            continue;
        }
        SetEvent(probe_start);
        const bool holds_shard = is_blocked(frees_done);
        const bool holds_depot = !holds_shard && is_blocked(mallocs_done);
        if (want_shard_lock ? holds_shard : holds_depot) {
            return true;
        }
        ResumeThread(worker);
        if (holds_shard) {
            WaitForSingleObject(frees_done, INFINITE);
        }
        if (holds_shard || holds_depot) {
            WaitForSingleObject(mallocs_done, INFINITE);
        }
    }
    return false;
}

// Built before the mlt lifetime object, so destroyed after it: the exit point has passed
// and the other threads are still alive.
struct OrphanLock {
    ~OrphanLock() {
        if (worker != nullptr) {
            mlt::test::check(suspend_lock_holder(), "worker caught holding the mlt lock");
        }
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
OrphanLock orphan_lock;

}  // namespace

int main(int argc, char** argv) {
    want_shard_lock = argc > 1 && std::strcmp(argv[1], "shard") == 0;
    plugin_fill_blocks();
    mlt::test::keep(std::malloc(24));
    worker_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    probe_start = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    frees_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    mallocs_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    CreateThread(nullptr, 0, &probe_locks, nullptr, 0, nullptr);
    worker = CreateThread(nullptr, 0, &churn_blocks, nullptr, 0, nullptr);
    WaitForSingleObject(worker_started, INFINITE);
    return 0;
}
