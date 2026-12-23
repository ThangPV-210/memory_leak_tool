#include "runtime/record_drop.h"

#include "runtime/exit_gate.h"
#include "runtime/heap_ids.h"
#include "runtime/registry.h"
#include "runtime/shutdown_lock.h"

namespace mlt::runtime {

core::LateDropLog late_drops;

namespace {

// Taken before any other mlt lock that the log needs.
SRWLOCK late_lock = SRWLOCK_INIT;

struct RegistryTarget {
    bool erase(const void* ptr, core::AllocRecord& record) { return erase_record(ptr, &record); }

    void insert(const void* ptr, std::size_t size, const core::AllocRecord& record) {
        insert_record(ptr, size, record.stack_id, record.kind, record.heap_id);
    }

    void apply_heap(const void* address, core::LateDropState state) {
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

void drop_record(const void* ptr) {
    if (ptr == nullptr) {
        return;
    }
    HookSlot* const slot = try_enter_hook();
    if (slot == nullptr) {
        late_drops.add_free(ptr);
        return;
    }
    untrack_block(ptr);
    leave_hook(*slot);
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
    old_block.was_tracked = untrack_block(ptr, &old_block.record);
    leave_hook(*slot);
    return old_block;
}

void end_resize(const ResizedBlock& old_block, const void* ptr, const void* moved,
                std::size_t size) {
    if (old_block.late != nullptr) {
        late_drops.end_resize(*old_block.late, moved, size);
        return;
    }
    if (!old_block.was_tracked) {
        return;
    }
    const core::AllocRecord& record = old_block.record;
    const void* const block = moved != nullptr ? moved : ptr;
    const std::size_t block_size = moved != nullptr ? size : record.size;
    // The gate may have closed during the real call.
    HookSlot* const slot = try_enter_hook();
    if (slot == nullptr) {
        late_drops.add_block(block, block_size, record);
        return;
    }
    track_block(block, block_size, record.stack_id, record.kind, record.heap_id);
    leave_hook(*slot);
}

void apply_open_late_drops(const void* tracked_ptr) {
    if (!acquire_lock(late_lock)) {
        return;
    }
    RegistryTarget target;
    late_drops.apply(target, tracked_ptr);
    ReleaseSRWLockExclusive(&late_lock);
}

bool reclaim_late_drop_lock() { return reclaim_lock(late_lock); }

}  // namespace mlt::runtime
