#include "runtime/heap_ids.h"

#include "runtime/exit_gate.h"
#include "runtime/registry.h"

namespace mlt::runtime {

namespace {

core::HeapTable::Slot* heap_slots = nullptr;
SRWLOCK table_lock = SRWLOCK_INIT;
// No heap may be retired while the records of another one at the same address are swept.
// Never held across the real HeapDestroy.
SRWLOCK destroy_lock = SRWLOCK_INIT;

core::HeapTable heap_table() { return {heap_slots, core::max_heap_slot_count}; }

// Unlike acquire_lock, a failure at process shutdown does not turn tracking off.
bool lock_unless_exiting(SRWLOCK& lock) {
    // The thread that made mlt give up may hold this lock too.
    if (has_lost_records()) {
        return false;
    }
    if (TryAcquireSRWLockExclusive(&lock)) {
        return true;
    }
    if (process_is_exiting()) {
        return false;
    }
    if (is_holding_up_exit()) {
        return acquire_lock(lock);
    }
    AcquireSRWLockExclusive(&lock);
    return true;
}

bool is_from_retired_heap(const core::AllocRecord& record, void* heap) {
    return heap_table().is_retired(heap, record.heap_id);
}

}  // namespace

void init_heap_ids() {
    // Pages stay untouched until used.
    heap_slots = static_cast<core::HeapTable::Slot*>(
        VirtualAlloc(nullptr, core::max_heap_slot_count * sizeof(core::HeapTable::Slot),
                     MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
}

std::uint16_t heap_id_of(HANDLE heap) {
    if (heap_slots == nullptr) {
        return core::unknown_heap_id;
    }
    const std::uint16_t known_id = heap_table().find(heap);
    if (known_id != core::unknown_heap_id || !lock_unless_exiting(table_lock)) {
        return known_id;
    }
    const std::uint16_t heap_id = heap_table().add(heap);
    ReleaseSRWLockExclusive(&table_lock);
    return heap_id;
}

bool is_id_of_heap(std::uint16_t heap_id, HANDLE heap) {
    return heap_slots != nullptr && heap_table().owns(heap, heap_id);
}

bool begin_heap_destroy(HANDLE heap) {
    if (heap_slots == nullptr || heap_table().find(heap) == core::unknown_heap_id ||
        !lock_unless_exiting(destroy_lock)) {
        return false;
    }
    bool retired = false;
    if (lock_unless_exiting(table_lock)) {
        retired = heap_table().retire(heap);
        ReleaseSRWLockExclusive(&table_lock);
    }
    ReleaseSRWLockExclusive(&destroy_lock);
    return retired;
}

void end_heap_destroy(HANDLE heap, bool destroyed) {
    if (!lock_unless_exiting(destroy_lock)) {
        return;
    }
    if (destroyed) {
        untrack_blocks(&is_from_retired_heap, heap);
    }
    if (lock_unless_exiting(table_lock)) {
        if (destroyed) {
            heap_table().release(heap);
        } else {
            heap_table().restore(heap);
        }
        ReleaseSRWLockExclusive(&table_lock);
    }
    ReleaseSRWLockExclusive(&destroy_lock);
}

}  // namespace mlt::runtime
