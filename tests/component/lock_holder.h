#pragma once

#include <windows.h>

#include <psapi.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace mlt::test {

// Enough blocks to reach every registry shard.
constexpr int probe_block_count = 4096;
// Four calls per level give a million call paths.
constexpr int path_length = 10;
constexpr DWORD blocked_timeout_ms = 300;
constexpr ULONGLONG search_timeout_ms = 20000;

inline bool want_shard_lock = false;
inline HANDLE worker = nullptr;
inline HANDLE worker_started = nullptr;
inline HANDLE probe_start = nullptr;
inline HANDLE frees_done = nullptr;
inline HANDLE mallocs_done = nullptr;
inline void* volatile probe_blocks[probe_block_count] = {};

inline std::atomic<bool> search_started{false};
inline std::atomic<unsigned> next_path{0};
inline volatile unsigned path_steps[4] = {};

// Every path returns through its own mix of the four calls, so it has its own stack.
__declspec(noinline) inline void* malloc_at_path(int levels_left, unsigned path) {
    if (levels_left == 0) {
        return std::malloc(16);
    }
    void* block = nullptr;
    switch (path % 4) {
        case 0:
            block = malloc_at_path(levels_left - 1, path / 4);
            path_steps[0] = path_steps[0] + 1;
            break;
        case 1:
            block = malloc_at_path(levels_left - 1, path / 4);
            path_steps[1] = path_steps[1] + 1;
            break;
        case 2:
            block = malloc_at_path(levels_left - 1, path / 4);
            path_steps[2] = path_steps[2] + 1;
            break;
        default:
            block = malloc_at_path(levels_left - 1, path / 4);
            path_steps[3] = path_steps[3] + 1;
            break;
    }
    return block;
}

// Only a stack mlt has not seen yet makes malloc take the depot lock.
inline void* malloc_from_new_stack() { return malloc_at_path(path_length, next_path++); }

inline DWORD WINAPI churn_blocks(void*) {
    SetEvent(worker_started);
    for (;;) {
        // New stacks only during the search, so the call paths do not run out before it.
        const bool needs_depot_lock = search_started && !want_shard_lock;
        void* volatile block = needs_depot_lock ? malloc_from_new_stack() : std::malloc(16);
        std::free(block);
    }
}

// free takes only a shard lock; the first malloc takes the depot lock.
inline DWORD WINAPI probe_locks(void*) {
    for (;;) {
        WaitForSingleObject(probe_start, INFINITE);
        for (void* volatile& block : probe_blocks) {
            std::free(block);
        }
        SetEvent(frees_done);
        for (void* volatile& block : probe_blocks) {
            block = &block == probe_blocks ? malloc_from_new_stack() : std::malloc(16);
        }
        SetEvent(mallocs_done);
    }
}

inline bool is_blocked(HANDLE done) {
    return WaitForSingleObject(done, blocked_timeout_ms) != WAIT_OBJECT_0;
}

// Suspends the worker; a thread stopped in mlt.dll code holds no CRT or Windows lock.
inline bool suspend_inside(const MODULEINFO& mlt) {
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
inline bool suspend_lock_holder() {
    MODULEINFO mlt{};
    K32GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(L"mlt.dll"), &mlt, sizeof(mlt));
    // The first round waits until the exit gate lets the probe through.
    SetEvent(probe_start);
    WaitForSingleObject(frees_done, INFINITE);
    WaitForSingleObject(mallocs_done, INFINITE);
    search_started = true;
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

// Call after resuming the worker, so ExitProcess kills no thread that holds the CRT heap lock.
inline void park_lock_workers() {
    MODULEINFO mlt{};
    K32GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(L"mlt.dll"), &mlt, sizeof(mlt));
    WaitForSingleObject(mallocs_done, INFINITE);
    while (!suspend_inside(mlt)) {
    }
}

// Call before the exit point; suspend_lock_holder then works after it.
inline void start_lock_workers() {
    worker_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    probe_start = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    frees_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    mallocs_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    CreateThread(nullptr, 0, &probe_locks, nullptr, 0, nullptr);
    worker = CreateThread(nullptr, 0, &churn_blocks, nullptr, 0, nullptr);
    WaitForSingleObject(worker_started, INFINITE);
}

}  // namespace mlt::test
