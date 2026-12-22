#pragma once

#include <cstddef>
#include <cstdint>

#include "core/ptr_table.h"
#include "core/raw_allocator.h"
#include "core/stats.h"

namespace mlt::runtime {

// Creates the private heap and the shard tables; must run before any hook.
bool init_registry();
// Allocates from the private heap, never from the CRT.
core::RawAllocator heap_allocator();

// Marks the thread as inside mlt; a nested guard reports entered() == false.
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
void release_reentry_guard();

bool track_block(const void* ptr, std::size_t size, std::uint32_t stack_id,
                 core::BlockKind kind = core::BlockKind::malloc_block);
// Returns false for an untracked address and leaves the stats untouched.
bool untrack_block(const void* ptr, core::AllocRecord* removed = nullptr);
bool find_block(const void* ptr, core::AllocRecord& found);

using BlockVisitor = void (*)(const void* ptr, const core::AllocRecord& record, void* context);
// Holds each shard lock in shared mode while visiting that shard.
void for_each_block(BlockVisitor visit, void* context);
// True when no shard lock is held; only meaningful once every other thread is gone.
bool registry_locks_free();

core::StatsSnapshot stats_snapshot();

}  // namespace mlt::runtime
