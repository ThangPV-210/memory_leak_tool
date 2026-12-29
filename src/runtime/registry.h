#pragma once

#include <windows.h>

#include <atomic>
#include <bitset>
#include <cstddef>
#include <cstdint>

#include "core/freed_table.h"
#include "core/heap_table.h"
#include "core/ptr_table.h"
#include "core/raw_allocator.h"
#include "core/stats.h"

namespace mlt::runtime {

constexpr unsigned shard_bits = 8;
constexpr std::size_t shard_count = std::size_t{1} << shard_bits;

// Creates the private heap and the shard tables; must run before any hook.
bool init_registry();
// Allocates from the private heap, never from the CRT.
core::RawAllocator heap_allocator();
// Its blocks are freed under mlt's own locks, so hooks must not touch it.
bool is_private_heap(HANDLE heap);

// True once ExitProcess has killed every other thread and started detaching DLLs.
bool process_is_exiting();
// A number that changes while threads take turns with a lock; without read it never does.
struct LockProgress {
    std::uint64_t (*read)(const void* source) = nullptr;
    const void* source = nullptr;

    std::uint64_t operator()() const { return read != nullptr ? read(source) : 0; }
};

// Returns false when a killed thread still holds the lock at process shutdown, or a suspended one
// holds up the exit with it. From then on every call fails at once.
bool acquire_lock(SRWLOCK& lock, LockProgress progress = {});

// Changes while any thread allocates or frees tracked blocks.
std::uint64_t tracking_activity();
// True after acquire_lock has failed or give_up_records was called.
bool has_lost_records();
// Makes every later acquire_lock fail at once.
void give_up_records();

enum class ThreadState : unsigned char { fresh, outside_mlt, inside_mlt };

// Marks the thread as inside mlt; returns false when it already was.
bool enter_reentry_guard();
// The same, but returns the mark, or null when it was already set.
ThreadState* set_reentry_mark();
// The first guard of this thread counts as nested and stays, so not even code of the program that
// Windows runs before the thread's own function is tracked. Set it while the thread is suspended.
void leave_thread_untracked(DWORD thread_id);
// Holds that mark; a nested guard reports entered() == false.
class ReentryGuard {
public:
    ReentryGuard() : mark_(set_reentry_mark()) {}
    ~ReentryGuard() {
        // The pointer spares finding the thread_local again. It is still valid here, as mlt.dll is
        // never unloaded and a thread that ends inside a guard never gets here. The exception is a
        // new handler that moves its fiber to another thread: this then writes one byte to the
        // first thread's memory, which is freed if that thread has ended.
        if (mark_ != nullptr) {
            *mark_ = ThreadState::outside_mlt;
        }
    }
    ReentryGuard(const ReentryGuard&) = delete;
    ReentryGuard& operator=(const ReentryGuard&) = delete;

    bool entered() const { return mark_ != nullptr; }

private:
    ThreadState* mark_;
};

// Clears the thread's guard before a call that never returns to the hook holding it.
// Returns whether a guard was held.
bool release_reentry_guard();

bool track_block(const void* ptr, std::size_t size, std::uint32_t stack_id,
                 core::BlockKind kind = core::BlockKind::malloc_block,
                 std::uint16_t heap_id = core::unknown_heap_id);
// Returns false for an untracked address and leaves the stats untouched.
bool untrack_block(const void* ptr, core::AllocRecord* removed = nullptr);
bool find_block(const void* ptr, core::AllocRecord& found);

// untrack_block for a block about to be freed; it also remembers the block for find_freed_block.
bool untrack_freed_block(const void* ptr, std::uint32_t free_stack_id, core::AllocRecord& removed);
// For a block that turned out to be another one, or to stay alive.
void forget_freed_block(const void* ptr);
// Also works after records were lost. Without memory for its table it finds nothing.
bool find_freed_block(const void* ptr, core::FreedBlock& found);

// The same without the late drops, for the code that applies them.
bool insert_record(const void* ptr, std::size_t size, std::uint32_t stack_id, core::BlockKind kind,
                   std::uint16_t heap_id);
bool erase_record(const void* ptr, core::AllocRecord* removed,
                  const std::uint32_t* free_stack_id = nullptr);

// Updates the record of a block that was resized without moving, in one step, so no report misses
// the block. The stack is that of the new call, or invalid_stack_id to keep the old one.
void update_resized(const void* ptr, std::size_t size, std::uint32_t stack_id);

using BlockFilter = bool (*)(const core::AllocRecord& record, void* context);
// Untracks every matching block; holds one shard lock at a time.
void untrack_blocks(BlockFilter matches, void* context);

using BlockVisitor = void (*)(const void* ptr, const core::AllocRecord& record, void* context);
// Holds each shard lock in shared mode while visiting that shard.
void for_each_block(BlockVisitor visit, void* context);

struct ScanResult {
    bool stopped_early = false;
    // Blocks went unrecorded after an exiting thread gave up an mlt lock.
    bool lost_records = false;
    std::bitset<shard_count> skipped_shards;

    bool is_complete() const { return !stopped_early && !lost_records && skipped_shards.none(); }
};

// Long enough for a preempted lock holder to run again.
constexpr ULONGLONG default_shard_wait_ms = 50;
// Once a scan has waited this long in all, it tries every later lock only once.
constexpr ULONGLONG default_scan_wait_ms = 1000;
// Like for_each_block, but ends soon after stop_requested is set, also while it waits for a lock,
// and skips a shard whose lock stays taken for shard_wait_ms. visit runs under that lock, so it
// must not call Windows, malloc or free, nor anything here that takes a shard lock. Even a complete
// scan is no snapshot: a block that is reallocated meanwhile may be seen twice or not at all. A
// thread killed inside the scan leaves the lock held, and the exit report is lost, so stop the scan
// and wait for its end before the process exits.
ScanResult scan_blocks(BlockVisitor visit, void* context, const std::atomic<bool>& stop_requested,
                       ULONGLONG shard_wait_ms = default_shard_wait_ms,
                       ULONGLONG scan_wait_ms = default_scan_wait_ms);

// See reclaim_lock; false when any shard lock is held or records are lost.
bool reclaim_registry_locks();

// False when a thread keeps a shard lock and shows no sign of releasing it, see wait_for_lock.
bool wait_for_registry_locks();

core::StatsSnapshot stats_snapshot();
// The same with the limits of scan_blocks; allocations and frees of a skipped shard are missing.
ScanResult scan_stats(core::StatsSnapshot& snapshot, const std::atomic<bool>& stop_requested);

}  // namespace mlt::runtime
