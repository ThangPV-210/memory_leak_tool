#pragma once

#include <windows.h>

#include <cstddef>

#include "core/late_drops.h"
#include "core/ptr_table.h"
#include "runtime/exit_gate.h"

namespace mlt::runtime {

// What the hooks in Windows DLLs do: they keep the records right, but never check, skip or hold
// a call. The calling thread may own a lock the exit needs, so none of this waits at the gate.
// Once the gate is closed, a change goes to a log that is applied before any record is touched.

// Each 64-byte entry takes memory only once it is used.
constexpr std::size_t late_drop_capacity = 65536;

extern core::LateDropLog late_drops;

struct ResizedBlock {
    core::AllocRecord record;
    // Set when the block lost its record; counts the call in active_resizes until end_resize.
    HookSlot* slot;
    // Set when the gate was closed.
    core::LateDrop* late;
};

// Without its memory every change after the gate closed counts as missed.
void init_late_drops();

// Call before the real release: once the block is freed, another thread may reuse its address.
// True when the gate was closed, so the drop went to the log.
bool drop_record(const void* ptr);
// Call around the real resize, also when it raises; a null moved leaves the old block tracked, with
// its old size.
ResizedBlock begin_resize(const void* ptr);
void end_resize(const ResizedBlock& old_block, const void* ptr, const void* moved,
                std::size_t size);
// Call after a resize that kept the address.
void note_resized_in_place(const void* ptr, std::size_t size);

// Makes the logged changes; tracked_ptr is the address about to get a new record, or null.
void apply_open_late_drops(const void* tracked_ptr);
inline void apply_late_drops(const void* tracked_ptr = nullptr) {
    late_drops.take_alloc(tracked_ptr);
    if (late_drops.has_open()) {
        apply_open_late_drops(tracked_ptr);
    }
}
// For a block about to be freed.
inline void apply_late_drops_before_erase(const void* ptr) {
    late_drops.take_alloc(ptr);
    if (late_drops.has_open()) {
        apply_open_late_drops(nullptr);
    }
}
// See reclaim_lock.
bool reclaim_late_drop_lock();
// Call only once every other thread is gone and the mlt locks are reclaimed.
void finish_late_drops();
// See wait_until_free.
bool wait_for_late_drop_lock(ULONGLONG deadline);
// True once a thread held the lock for so long that mlt gave the log up.
bool is_late_drop_lock_stuck();

// True when a record may have outlived its block.
inline bool has_missed_drop() { return late_drops.is_full() || is_late_drop_lock_stuck(); }

}  // namespace mlt::runtime
