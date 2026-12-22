#pragma once

#include <windows.h>

#include <psapi.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "core/hash.h"
#include "scenario.h"

namespace mlt::test {

// CMake reads the shard bits from registry.cpp.
constexpr unsigned shard_bits = MLT_SHARD_BITS;
constexpr std::size_t shard_count = std::size_t{1} << shard_bits;
// Random addresses miss a shard about once in 10^11 runs.
constexpr std::size_t candidate_count = shard_count * 32;
// Four calls per level give a million call paths.
constexpr int path_length = 10;
constexpr DWORD blocked_timeout_ms = 300;
constexpr ULONGLONG search_timeout_ms = 20000;

// Done stays set while the probe is idle, so waiting for it twice is safe.
struct Probe {
    HANDLE start = nullptr;
    HANDLE done = nullptr;
};

inline bool want_shard_lock = false;
inline HANDLE worker = nullptr;
inline HANDLE worker_started = nullptr;
inline Probe shard_probe;
inline Probe depot_probe;
// Block i lies in registry shard i.
inline void* shard_blocks[shard_count] = {};
inline void* candidates[candidate_count] = {};
inline std::atomic<bool> covers_every_shard{false};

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

inline std::size_t shard_of(const void* block) {
    return core::mix64(reinterpret_cast<std::uintptr_t>(block)) >> (64 - shard_bits);
}

inline void fill_shard_blocks() {
    for (void*& block : candidates) {
        block = std::malloc(16);
    }
    std::size_t covered_count = 0;
    for (void* block : candidates) {
        void*& shard_block = shard_blocks[shard_of(block)];
        if (shard_block == nullptr) {
            shard_block = block;
            ++covered_count;
        } else {
            std::free(block);
        }
    }
    covers_every_shard = covered_count == shard_count;
}

// A realloc that fails takes the shard lock and leaves the block at its address.
inline DWORD WINAPI probe_shard_locks(void*) {
    for (;;) {
        WaitForSingleObject(shard_probe.start, INFINITE);
        for (void* block : shard_blocks) {
            if (std::realloc(block, SIZE_MAX) != nullptr) {
                covers_every_shard = false;
            }
        }
        SetEvent(shard_probe.done);
    }
}

// Takes the depot lock, then the shard lock of the new block.
inline DWORD WINAPI probe_depot_lock(void*) {
    for (;;) {
        WaitForSingleObject(depot_probe.start, INFINITE);
        std::free(malloc_from_new_stack());
        SetEvent(depot_probe.done);
    }
}

inline void start_probe(const Probe& probe) {
    ResetEvent(probe.done);
    SetEvent(probe.start);
}

inline bool is_blocked(const Probe& probe) {
    return WaitForSingleObject(probe.done, blocked_timeout_ms) != WAIT_OBJECT_0;
}

// Needs a running worker, which releases any lock a probe waits for.
inline void wait_for_probes() {
    WaitForSingleObject(shard_probe.done, INFINITE);
    WaitForSingleObject(depot_probe.done, INFINITE);
}

inline bool worker_holds_wanted_lock() {
    if (want_shard_lock) {
        start_probe(shard_probe);
        return is_blocked(shard_probe);
    }
    start_probe(depot_probe);
    if (!is_blocked(depot_probe)) {
        return false;
    }
    // The depot probe may have stopped at a shard lock instead.
    start_probe(shard_probe);
    return !is_blocked(shard_probe);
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
    // The first round waits until the exit gate lets the probes through.
    start_probe(shard_probe);
    start_probe(depot_probe);
    wait_for_probes();
    search_started = true;
    const ULONGLONG deadline = GetTickCount64() + search_timeout_ms;
    bool caught = false;
    while (!caught && GetTickCount64() < deadline) {
        if (!suspend_inside(mlt)) {
            continue;
        }
        caught = worker_holds_wanted_lock();
        if (!caught) {
            ResumeThread(worker);
            wait_for_probes();
        }
    }
    check(covers_every_shard, "a probe block in every registry shard");
    return caught;
}

// Call with the worker running, so ExitProcess kills no thread that holds the CRT heap lock.
inline void park_lock_workers() {
    MODULEINFO mlt{};
    K32GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(L"mlt.dll"), &mlt, sizeof(mlt));
    wait_for_probes();
    while (!suspend_inside(mlt)) {
    }
}

inline void create_probe(Probe& probe, LPTHREAD_START_ROUTINE run) {
    probe.start = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    probe.done = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
}

// Call before the exit point; suspend_lock_holder then works after it.
inline void start_lock_workers() {
    fill_shard_blocks();
    worker_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    create_probe(shard_probe, &probe_shard_locks);
    create_probe(depot_probe, &probe_depot_lock);
    worker = CreateThread(nullptr, 0, &churn_blocks, nullptr, 0, nullptr);
    WaitForSingleObject(worker_started, INFINITE);
}

}  // namespace mlt::test
