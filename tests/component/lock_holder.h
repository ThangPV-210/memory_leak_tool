#pragma once

#include <windows.h>

#include <psapi.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "core/hash.h"
#include "scenario.h"
#include "unhooked_crt.h"

namespace mlt::test {

// CMake reads the shard bits from registry.cpp.
constexpr unsigned shard_bits = MLT_SHARD_BITS;
constexpr std::size_t shard_count = std::size_t{1} << shard_bits;
// Random addresses miss a shard about once in 10^11 runs.
constexpr std::size_t candidate_count = shard_count * 32;
// Four calls per level give 67 million call paths; a full search uses a few million.
constexpr int path_length = 13;
constexpr ULONGLONG search_timeout_ms = 20000;

// Done stays set while the probe is idle, so waiting for it twice is safe.
struct Probe {
    HANDLE thread = nullptr;
    HANDLE start = nullptr;
    HANDLE done = nullptr;
};

inline bool want_shard_lock = false;
inline HANDLE worker = nullptr;
inline HANDLE worker_started = nullptr;
inline std::atomic<unsigned> worker_rounds{0};
inline HANDLE short_timer = nullptr;
inline Probe shard_probe;
inline Probe depot_probe;
inline void* depot_probe_block = nullptr;
inline ULONGLONG search_deadline = 0;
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
        ++worker_rounds;
    }
}

// HeapDestroy sweeps every shard, so this thread holds a shard lock most of the time. One that only
// allocates is rarely caught past the exit gate.
inline DWORD WINAPI churn_heaps(void*) {
    SetEvent(worker_started);
    for (;;) {
        const HANDLE heap = HeapCreate(0, 0, 0);
        HeapAlloc(heap, 0, 16);
        HeapDestroy(heap);
        ++worker_rounds;
    }
}

inline std::size_t shard_of(const void* block) {
    return core::mix64(reinterpret_cast<std::uintptr_t>(block)) >> (64 - shard_bits);
}

inline void fill_shard_blocks() {
    for (void*& block : candidates) {
        // Not seen by mlt, so realloc skips the freed-block locks that only tracked blocks use.
        block = unseen_recalloc(nullptr, 1, 16);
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

// The main thread frees the block later, because free may spin on a freed-block lock.
inline DWORD WINAPI probe_depot_lock(void*) {
    for (;;) {
        WaitForSingleObject(depot_probe.start, INFINITE);
        depot_probe_block = malloc_from_new_stack();
        SetEvent(depot_probe.done);
    }
}

inline void start_probe(const Probe& probe) {
    ResetEvent(probe.done);
    SetEvent(probe.start);
}

inline bool is_done(const Probe& probe, DWORD timeout_ms = 0) {
    return WaitForSingleObject(probe.done, timeout_ms) == WAIT_OBJECT_0;
}

// Needs a running worker, which releases any lock a probe waits for.
inline void finish_probes() {
    WaitForSingleObject(shard_probe.done, INFINITE);
    WaitForSingleObject(depot_probe.done, INFINITE);
    std::free(depot_probe_block);
    depot_probe_block = nullptr;
}

inline bool is_inside(HMODULE module, DWORD64 address) {
    void* base = nullptr;
    return RtlPcToFileHeader(reinterpret_cast<void*>(address), &base) != nullptr && base == module;
}

// True only for a thread asleep in the ntdll lock wait that mlt.dll called, never for a slow one.
inline bool waits_for_mlt_lock(HANDLE thread) {
    constexpr DWORD64 syscall_stub_size = 32;
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    static const auto wait_stub =
        reinterpret_cast<DWORD64>(GetProcAddress(ntdll, "NtWaitForAlertByThreadId"));
    SuspendThread(thread);
    CONTEXT context{};
    context.ContextFlags = CONTEXT_FULL;
    GetThreadContext(thread, &context);
    const bool is_waiting = context.Rip - wait_stub < syscall_stub_size;
    while (is_waiting && is_inside(ntdll, context.Rip)) {
        DWORD64 image_base = 0;
        RUNTIME_FUNCTION* const function =
            RtlLookupFunctionEntry(context.Rip, &image_base, nullptr);
        if (function == nullptr) {
            // The stub is a leaf, so its return address is on top of the stack.
            context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
            context.Rsp += sizeof(DWORD64);
            continue;
        }
        void* handler_data = nullptr;
        DWORD64 frame = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, context.Rip, function, &context,
                         &handler_data, &frame, nullptr);
    }
    ResumeThread(thread);
    return is_waiting && is_inside(GetModuleHandleW(L"mlt.dll"), context.Rip);
}

// The suspended worker is the only possible holder, so a probe that waits stays blocked.
inline bool is_blocked(const Probe& probe) {
    while (!is_done(probe, 1) && GetTickCount64() < search_deadline) {
        if (waits_for_mlt_lock(probe.thread)) {
            return true;
        }
    }
    return false;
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
    return !is_blocked(shard_probe) && is_done(shard_probe);
}

// On a busy PC, a worker stopped again too early would never leave its place.
inline void let_worker_run() {
    LARGE_INTEGER half_millisecond;
    half_millisecond.QuadPart = -5000;
    const unsigned stopped_round = worker_rounds;
    ResumeThread(worker);
    while (worker_rounds == stopped_round) {
        // Sleep(1) often takes 15 ms, which leaves too few tries.
        SetWaitableTimer(short_timer, &half_millisecond, 0, nullptr, nullptr, FALSE);
        WaitForSingleObject(short_timer, INFINITE);
    }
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
    let_worker_run();
    return false;
}

// Leaves the worker suspended while it holds the wanted mlt lock.
inline bool suspend_lock_holder(ULONGLONG timeout_ms = search_timeout_ms) {
    MODULEINFO mlt{};
    K32GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(L"mlt.dll"), &mlt, sizeof(mlt));
    // The first round waits until the exit gate lets the probes through.
    start_probe(shard_probe);
    start_probe(depot_probe);
    finish_probes();
    search_started = true;
    search_deadline = GetTickCount64() + timeout_ms;
    bool caught = false;
    while (!caught && GetTickCount64() < search_deadline) {
        if (!suspend_inside(mlt)) {
            continue;
        }
        caught = worker_holds_wanted_lock();
        if (!caught) {
            let_worker_run();
            finish_probes();
        }
    }
    check(covers_every_shard, "a probe block in every registry shard");
    return caught;
}

// Call with the worker running, so ExitProcess kills no thread that holds the CRT heap lock.
inline void park_lock_workers() {
    MODULEINFO mlt{};
    K32GetModuleInformation(GetCurrentProcess(), GetModuleHandleW(L"mlt.dll"), &mlt, sizeof(mlt));
    finish_probes();
    while (!suspend_inside(mlt)) {
    }
}

inline void create_probe(Probe& probe, LPTHREAD_START_ROUTINE run) {
    probe.start = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    probe.done = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    probe.thread = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
}

// Call before the exit point; suspend_lock_holder then works after it.
inline void start_lock_workers(LPTHREAD_START_ROUTINE run = &churn_blocks) {
    fill_shard_blocks();
    worker_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    short_timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                         TIMER_ALL_ACCESS);
    create_probe(shard_probe, &probe_shard_locks);
    create_probe(depot_probe, &probe_depot_lock);
    worker = CreateThread(nullptr, 0, run, nullptr, 0, nullptr);
    WaitForSingleObject(worker_started, INFINITE);
}

}  // namespace mlt::test
