#include "runtime/record_drop.h"

#include <atomic>

#include "core/stack_depot.h"
#include "runtime/exit_gate.h"
#include "runtime/heap_ids.h"
#include "runtime/registry.h"
#include "runtime/shutdown_lock.h"

namespace mlt::runtime {

core::LateDropLog late_drops;

namespace {

// Taken before any other mlt lock that the log needs.
SRWLOCK late_lock = SRWLOCK_INIT;
constexpr ULONGLONG longest_late_lock_wait_ms = 1000;
// Never cleared: a caller went on without the log, so an old entry could hit a newer record.
std::atomic<bool> late_lock_stuck{false};

// A suspended thread may own the lock for good, so a live process never waits for long.
bool acquire_late_lock() {
    if (late_lock_stuck) {
        return false;
    }
    if (process_is_exiting()) {
        return acquire_lock(late_lock);
    }
    if (try_lock_until(late_lock, GetTickCount64() + longest_late_lock_wait_ms)) {
        return true;
    }
    late_lock_stuck = true;
    return false;
}

// Changes nothing once the log is given up, in case the thread that held the lock runs on.
struct RegistryTarget {
    bool erase(const void* ptr, core::AllocRecord& record) {
        return !late_lock_stuck && erase_record(ptr, &record);
    }

    void insert(const void* ptr, std::size_t size, const core::AllocRecord& record) {
        if (!late_lock_stuck) {
            insert_record(ptr, size, record.stack_id, record.kind, record.heap_id);
        }
    }

    void apply_heap(const void* address, core::LateDropState state) {
        if (late_lock_stuck) {
            return;
        }
        const HANDLE heap = const_cast<void*>(address);
        if (state != core::LateDropState::heap_dying || begin_heap_destroy(heap)) {
            end_heap_destroy(heap, state != core::LateDropState::heap_kept);
        }
    }
};

}  // namespace

void init_late_drops() {
    late_drops.init(static_cast<core::LateDrop*>(
                        VirtualAlloc(nullptr, late_drop_capacity * sizeof(core::LateDrop),
                                     MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)),
                    late_drop_capacity);
}

bool drop_record(const void* ptr) {
    if (ptr == nullptr) {
        return false;
    }
    HookSlot* const slot = try_enter_hook();
    if (slot == nullptr) {
        late_drops.add_free(ptr);
        return true;
    }
    untrack_block(ptr);
    leave_record_hook(*slot);
    return false;
}

ResizedBlock begin_resize(const void* ptr) {
    ResizedBlock old_block{};
    if (ptr == nullptr) {
        return old_block;
    }
    HookSlot* const slot = try_enter_hook();
    if (slot == nullptr) {
        old_block.late = late_drops.begin_resize(ptr);
        return old_block;
    }
    if (untrack_block(ptr, &old_block.record)) {
        // Before the hook is left, so a gate that closes now sees it.
        ++slot->active_resizes;
        old_block.slot = slot;
    }
    leave_record_hook(*slot);
    return old_block;
}

void end_resize(const ResizedBlock& old_block, const void* ptr, const void* moved,
                std::size_t size) {
    if (old_block.late != nullptr) {
        late_drops.end_resize(*old_block.late, moved, size);
        return;
    }
    if (old_block.slot == nullptr) {
        return;
    }
    const core::AllocRecord& record = old_block.record;
    const void* const block = moved != nullptr ? moved : ptr;
    const std::size_t block_size = moved != nullptr ? size : record.size;
    // The gate may have closed during the real call.
    HookSlot* const slot = try_enter_hook();
    if (slot != nullptr || scan_waits_for_resizes) {
        track_block(block, block_size, record.stack_id, record.kind, record.heap_id);
    } else {
        late_drops.add_block(block, block_size, record);
    }
    if (slot != nullptr) {
        leave_record_hook(*slot);
    }
    --old_block.slot->active_resizes;
}

void note_resized_in_place(const void* ptr, std::size_t size) {
    HookSlot* const slot = try_enter_hook();
    if (slot == nullptr) {
        core::LateDrop* const late = late_drops.begin_resize(ptr);
        if (late != nullptr) {
            late_drops.end_resize(*late, ptr, size);
        }
        return;
    }
    update_resized(ptr, size, core::invalid_stack_id);
    leave_record_hook(*slot);
}

void apply_open_late_drops(const void* tracked_ptr) {
    if (!acquire_late_lock()) {
        return;
    }
    RegistryTarget target;
    late_drops.apply(target, tracked_ptr);
    ReleaseSRWLockExclusive(&late_lock);
}

bool reclaim_late_drop_lock() { return reclaim_lock(late_lock); }

void finish_late_drops() {
    static bool is_finished = false;
    if (is_finished) {
        return;
    }
    is_finished = true;
    RegistryTarget target;
    late_drops.apply(target, nullptr);
    late_drops.drop_unfinished();
}

bool wait_for_late_drop_lock(ULONGLONG deadline) { return wait_until_free(late_lock, deadline); }

bool is_late_drop_lock_stuck() { return late_lock_stuck; }

}  // namespace mlt::runtime
