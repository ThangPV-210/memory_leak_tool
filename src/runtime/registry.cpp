#include "runtime/registry.h"

#include <windows.h>

#include <intrin.h>

#include <new>

#include "core/hash.h"
#include "core/stack_depot.h"
#include "core/thread_locals.h"
#include "runtime/exit_gate.h"
#include "runtime/record_drop.h"
#include "runtime/shutdown_lock.h"

// Padding from alignas is intended.
#pragma warning(disable : 4324)

namespace mlt::runtime {

namespace {

// One cache line apart, so threads on different shards never share a line.
struct alignas(64) Shard {
    SRWLOCK lock = SRWLOCK_INIT;
    core::PtrTable table{heap_allocator()};
    core::BlockCounters counters;
};

using ShutdownInProgressFn = BOOLEAN(NTAPI*)();

HANDLE private_heap = nullptr;
ShutdownInProgressFn shutdown_in_progress = nullptr;
// Set once a killed or suspended thread is found to keep an mlt lock at exit. Never cleared, since
// blocks go unrecorded from then on.
std::atomic<bool> lock_orphaned{false};
Shard* shards = nullptr;
// The lock of a block's shard guards its slot here. Null when there was no memory for it.
core::FreedBlock* freed_slots = nullptr;
static_assert(core::freed_slot_bits >= shard_bits, "a freed slot must belong to one shard");
core::LiveBytes live_bytes;
thread_local ThreadState thread_state = ThreadState::fresh;
std::atomic<DWORD> untracked_thread_id{0};
// For the thread that runs the exit without thread_locals. Only used once process_is_exiting:
// ntdll sets that after it has killed every other thread, so no two threads share this.
ThreadState last_thread_state = ThreadState::outside_mlt;

// A thread without thread_locals that is not the last one, such as one created with
// THREAD_CREATE_FLAGS_SKIP_THREAD_ATTACH, has no place for its state. Its guards count as nested: a
// free drops the record, nothing else.
__declspec(noinline) ThreadState* set_mark_without_locals() {
    if (!process_is_exiting() || last_thread_state == ThreadState::inside_mlt) {
        return nullptr;
    }
    last_thread_state = ThreadState::inside_mlt;
    return &last_thread_state;
}

__declspec(noinline) bool leave_guard_without_locals() {
    if (!process_is_exiting()) {
        return false;
    }
    const bool was_inside = last_thread_state == ThreadState::inside_mlt;
    last_thread_state = ThreadState::outside_mlt;
    return was_inside;
}

// Kept out of the hooks, which nearly always find outside_mlt.
__declspec(noinline) ThreadState* set_first_or_nested_mark() {
    const bool entered =
        thread_state == ThreadState::fresh && GetCurrentThreadId() != untracked_thread_id;
    thread_state = ThreadState::inside_mlt;
    return entered ? &thread_state : nullptr;
}

void* heap_allocate(std::size_t bytes, void*) { return HeapAlloc(private_heap, 0, bytes); }

void heap_deallocate(void* ptr, void*) { HeapFree(private_heap, 0, ptr); }

// High hash bits pick the shard; PtrTable uses the low bits for the slot.
Shard& shard_of(const void* ptr) {
    const std::uint64_t hash = core::mix64(reinterpret_cast<std::uintptr_t>(ptr));
    return shards[hash >> (64 - shard_bits)];
}

template <class Visitor>
ScanResult scan_shards(const std::atomic<bool>& stop_requested, ULONGLONG shard_wait_ms,
                       ULONGLONG scan_wait_ms, Visitor visit) {
    ScanResult result;
    ULONGLONG wait_left = scan_wait_ms;
    for (std::size_t index = 0; index < shard_count; ++index) {
        if (stop_requested) {
            result.stopped_early = true;
            break;
        }
        Shard& shard = shards[index];
        const ULONGLONG wait_start = GetTickCount64();
        const ULONGLONG longest_wait = shard_wait_ms < wait_left ? shard_wait_ms : wait_left;
        const bool is_locked =
            try_lock_shared_until(shard.lock, wait_start + longest_wait, stop_requested);
        const ULONGLONG waited = GetTickCount64() - wait_start;
        wait_left -= waited < wait_left ? waited : wait_left;
        if (!is_locked) {
            result.skipped_shards[index] = true;
            continue;
        }
        visit(shard);
        ReleaseSRWLockShared(&shard.lock);
    }
    result.lost_records = lock_orphaned;
    return result;
}

LockProgress progress_of(const Shard& shard) {
    return {[](const void* counters) {
                return static_cast<const core::BlockCounters*>(counters)->change_count();
            },
            &shard.counters};
}

}  // namespace

bool init_registry() {
    private_heap = HeapCreate(0, 0, 0);
    if (private_heap == nullptr) {
        return false;
    }
    shutdown_in_progress = reinterpret_cast<ShutdownInProgressFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDllShutdownInProgress"));
    // HeapAlloc aligns to 16 bytes only.
    void* storage = VirtualAlloc(nullptr, sizeof(Shard) * shard_count, MEM_RESERVE | MEM_COMMIT,
                                 PAGE_READWRITE);
    if (storage == nullptr) {
        return false;
    }
    // Never destroyed: hooks may still run after DLL_PROCESS_DETACH.
    shards = static_cast<Shard*>(storage);
    for (std::size_t index = 0; index < shard_count; ++index) {
        new (&shards[index]) Shard();
    }
    // Pages stay untouched until used.
    freed_slots = static_cast<core::FreedBlock*>(
        VirtualAlloc(nullptr, core::freed_slot_count * sizeof(core::FreedBlock),
                     MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    return true;
}

bool process_is_exiting() { return shutdown_in_progress != nullptr && shutdown_in_progress(); }

bool acquire_lock(SRWLOCK& lock, LockProgress progress) {
    if (lock_orphaned) {
        return false;
    }
    if (TryAcquireSRWLockExclusive(&lock)) {
        return true;
    }
    // Waiting here at shutdown would make ntdll end the process on the spot.
    if (process_is_exiting()) {
        lock_orphaned = true;
        return false;
    }
    if (is_holding_up_exit()) {
        const LockLimits limits{longest_lock_wait_ms, longest_busy_lock_wait_ms};
        if (wait_for_lock(lock, progress, &tracking_activity, limits) == LockWait::taken) {
            return true;
        }
        lock_orphaned = true;
        return false;
    }
    AcquireSRWLockExclusive(&lock);
    return true;
}

std::uint64_t tracking_activity() {
    std::uint64_t count = 0;
    for (std::size_t index = 0; index < shard_count; ++index) {
        count += shards[index].counters.change_count();
    }
    return count;
}

bool has_lost_records() { return lock_orphaned; }

void give_up_records() { lock_orphaned = true; }

core::RawAllocator heap_allocator() { return {&heap_allocate, &heap_deallocate, nullptr}; }

bool is_private_heap(HANDLE heap) { return heap == private_heap; }

ThreadState* set_reentry_mark() {
    if (!core::has_thread_locals()) {
        return set_mark_without_locals();
    }
    ThreadState& state = thread_state;
    if (state == ThreadState::outside_mlt) {
        state = ThreadState::inside_mlt;
        return &state;
    }
    return set_first_or_nested_mark();
}

bool enter_reentry_guard() { return set_reentry_mark() != nullptr; }

void leave_thread_untracked(DWORD thread_id) { untracked_thread_id = thread_id; }

bool release_reentry_guard() {
    if (!core::has_thread_locals()) {
        return leave_guard_without_locals();
    }
    const bool was_inside = thread_state == ThreadState::inside_mlt;
    thread_state = ThreadState::outside_mlt;
    return was_inside;
}

bool track_block(const void* ptr, std::size_t size, std::uint32_t stack_id, core::BlockKind kind,
                 std::uint16_t heap_id) {
    apply_late_drops(ptr);
    return insert_record(ptr, size, stack_id, kind, heap_id);
}

bool untrack_block(const void* ptr, core::AllocRecord* removed) {
    apply_late_drops_before_erase(ptr);
    return erase_record(ptr, removed);
}

void update_resized(const void* ptr, std::size_t size, std::uint32_t stack_id) {
    // Or the record of a block that a Windows DLL freed late could pass for this one.
    apply_late_drops();
    core::AllocRecord record{};
    if (find_block(ptr, record)) {
        track_block(ptr, size, stack_id != core::invalid_stack_id ? stack_id : record.stack_id,
                    record.kind, record.heap_id);
    }
}

bool untrack_freed_block(const void* ptr, std::uint32_t free_stack_id, core::AllocRecord& removed) {
    apply_late_drops_before_erase(ptr);
    return erase_record(ptr, &removed, &free_stack_id);
}

void forget_freed_block(const void* ptr) {
    Shard& shard = shard_of(ptr);
    if (freed_slots == nullptr || !acquire_lock(shard.lock, progress_of(shard))) {
        return;
    }
    core::FreedTable(freed_slots).forget(ptr);
    ReleaseSRWLockExclusive(&shard.lock);
}

bool find_freed_block(const void* ptr, core::FreedBlock& found) {
    constexpr ULONGLONG longest_wait_ms = 50;
    Shard& shard = shard_of(ptr);
    if (freed_slots == nullptr) {
        return false;
    }
    // Never waits for good: at shutdown a killed thread may hold the lock forever. Once that is
    // known, not even briefly, since a program can free thousands of blocks wrongly while it exits.
    const bool is_locked = lock_orphaned
                               ? TryAcquireSRWLockExclusive(&shard.lock) != 0
                               : try_lock_until(shard.lock, GetTickCount64() + longest_wait_ms);
    if (!is_locked) {
        return false;
    }
    const bool is_known = core::FreedTable(freed_slots).find(ptr, found);
    ReleaseSRWLockExclusive(&shard.lock);
    return is_known;
}

bool insert_record(const void* ptr, std::size_t size, std::uint32_t stack_id, core::BlockKind kind,
                   std::uint16_t heap_id) {
    // The CPU clock orders blocks across threads without a counter they would fight over.
    const core::AllocRecord record{size, __rdtsc(), stack_id, kind, 0, heap_id};
    Shard& shard = shard_of(ptr);
    if (!acquire_lock(shard.lock, progress_of(shard))) {
        return false;
    }
    // A stale entry means the old block was freed behind our back.
    bool replaced = false;
    core::AllocRecord stale{};
    const bool inserted = shard.table.insert(ptr, record, replaced, stale);
    if (replaced) {
        shard.counters.on_free();
    }
    if (inserted) {
        shard.counters.on_alloc(size);
    }
    ReleaseSRWLockExclusive(&shard.lock);
    if (replaced) {
        live_bytes.on_free(stale.size);
    }
    if (inserted) {
        live_bytes.on_alloc(size);
    }
    return inserted;
}

bool erase_record(const void* ptr, core::AllocRecord* removed, const std::uint32_t* free_stack_id) {
    core::AllocRecord record{};
    Shard& shard = shard_of(ptr);
    if (!acquire_lock(shard.lock, progress_of(shard))) {
        return false;
    }
    const bool erased = shard.table.erase(ptr, &record);
    if (erased) {
        shard.counters.on_free();
        if (free_stack_id != nullptr && freed_slots != nullptr) {
            core::FreedTable(freed_slots).remember(ptr, record, *free_stack_id);
        }
    }
    ReleaseSRWLockExclusive(&shard.lock);
    if (!erased) {
        return false;
    }
    // Size comes from the erased record, so live bytes never underflow.
    live_bytes.on_free(record.size);
    if (removed != nullptr) {
        *removed = record;
    }
    return true;
}

void untrack_blocks(BlockFilter matches, void* context) {
    for (std::size_t index = 0; index < shard_count; ++index) {
        Shard& shard = shards[index];
        if (!acquire_lock(shard.lock, progress_of(shard))) {
            return;
        }
        std::size_t removed_bytes = 0;
        shard.table.erase_if(
            [&](const core::AllocRecord& record) { return matches(record, context); },
            [&](const core::AllocRecord& record) {
                shard.counters.on_free();
                removed_bytes += record.size;
            });
        ReleaseSRWLockExclusive(&shard.lock);
        live_bytes.on_free(removed_bytes);
    }
}

bool find_block(const void* ptr, core::AllocRecord& found) {
    Shard& shard = shard_of(ptr);
    if (!acquire_lock(shard.lock, progress_of(shard))) {
        return false;
    }
    const core::AllocRecord* const record = shard.table.find(ptr);
    if (record != nullptr) {
        found = *record;
    }
    ReleaseSRWLockExclusive(&shard.lock);
    return record != nullptr;
}

void for_each_block(BlockVisitor visit, void* context) {
    for (std::size_t index = 0; index < shard_count; ++index) {
        Shard& shard = shards[index];
        AcquireSRWLockShared(&shard.lock);
        shard.table.for_each(
            [&](const void* ptr, const core::AllocRecord& record) { visit(ptr, record, context); });
        ReleaseSRWLockShared(&shard.lock);
    }
}

ScanResult scan_blocks(BlockVisitor visit, void* context, const std::atomic<bool>& stop_requested,
                       ULONGLONG shard_wait_ms, ULONGLONG scan_wait_ms) {
    return scan_shards(stop_requested, shard_wait_ms, scan_wait_ms, [&](const Shard& shard) {
        shard.table.for_each(
            [&](const void* ptr, const core::AllocRecord& record) { visit(ptr, record, context); });
    });
}

bool reclaim_registry_locks() {
    // The lock may be free again, but the records are wrong.
    if (lock_orphaned) {
        return false;
    }
    for (std::size_t index = 0; index < shard_count; ++index) {
        if (!reclaim_lock(shards[index].lock)) {
            return false;
        }
    }
    return true;
}

bool wait_for_registry_locks() {
    for (std::size_t index = 0; index < shard_count; ++index) {
        Shard& shard = shards[index];
        if (!is_lock_alive(shard.lock, progress_of(shard), &tracking_activity)) {
            return false;
        }
    }
    return true;
}

core::StatsSnapshot stats_snapshot() {
    core::StatsSnapshot snapshot{};
    for (std::size_t index = 0; index < shard_count; ++index) {
        Shard& shard = shards[index];
        AcquireSRWLockShared(&shard.lock);
        shard.counters.add_to(snapshot);
        ReleaseSRWLockShared(&shard.lock);
    }
    live_bytes.add_to(snapshot);
    return snapshot;
}

ScanResult scan_stats(core::StatsSnapshot& snapshot, const std::atomic<bool>& stop_requested) {
    snapshot = {};
    const ScanResult result =
        scan_shards(stop_requested, default_shard_wait_ms, default_scan_wait_ms,
                    [&](const Shard& shard) { shard.counters.add_to(snapshot); });
    live_bytes.add_to(snapshot);
    return result;
}

}  // namespace mlt::runtime
