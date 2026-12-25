#pragma once

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "core/heap_table.h"
#include "core/ptr_table.h"
#include "core/raw_allocator.h"
#include "core/stats.h"

namespace mlt::runtime {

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

// Marks the thread as inside mlt; returns false when it already was.
bool enter_reentry_guard();
// Holds that mark; a nested guard reports entered() == false.
class ReentryGuard {
public:
    ReentryGuard();
    ~ReentryGuard();
    ReentryGuard(const ReentryGuard&) = delete;
    ReentryGuard& operator=(const ReentryGuard&) = delete;

    bool entered() const { return entered_; }

private:
    bool entered_;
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

// The same without the late drops, for the code that applies them.
bool insert_record(const void* ptr, std::size_t size, std::uint32_t stack_id, core::BlockKind kind,
                   std::uint16_t heap_id);
bool erase_record(const void* ptr, core::AllocRecord* removed);

using BlockFilter = bool (*)(const core::AllocRecord& record, void* context);
// Untracks every matching block; holds one shard lock at a time.
void untrack_blocks(BlockFilter matches, void* context);

using BlockVisitor = void (*)(const void* ptr, const core::AllocRecord& record, void* context);
// Holds each shard lock in shared mode while visiting that shard.
void for_each_block(BlockVisitor visit, void* context);

struct ScanResult {
    bool stopped_early = false;
    std::size_t skipped_shards = 0;

    bool is_complete() const { return !stopped_early && skipped_shards == 0; }
};

// Long enough for a preempted lock holder to run again.
constexpr ULONGLONG default_shard_wait_ms = 50;
// Like for_each_block, but looks at stop_requested before each shard and skips a shard whose lock
// stays taken for shard_wait_ms. visit runs under that lock, so it must not call Windows.
ScanResult scan_blocks(BlockVisitor visit, void* context, const std::atomic<bool>& stop_requested,
                       ULONGLONG shard_wait_ms = default_shard_wait_ms);

// See reclaim_lock; false when any shard lock is held or records are lost.
bool reclaim_registry_locks();

// False when a thread keeps a shard lock and shows no sign of releasing it, see wait_for_lock.
bool wait_for_registry_locks();

core::StatsSnapshot stats_snapshot();

}  // namespace mlt::runtime
