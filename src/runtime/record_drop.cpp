#include "runtime/record_drop.h"

#include <atomic>

#include "runtime/exit_gate.h"
#include "runtime/registry.h"

namespace mlt::runtime {

namespace {

std::atomic<bool> missed_drop{false};
thread_local const void* block_in_release = nullptr;

}  // namespace

DroppedRecord drop_record(const void* ptr) {
    DroppedRecord dropped{};
    if (ptr == nullptr) {
        return dropped;
    }
    if (ptr == block_in_release) {
        // Only once: after this call the address may belong to another block.
        block_in_release = nullptr;
        return dropped;
    }
    HookSlot* const slot = try_enter_hook();
    if (slot == nullptr) {
        note_missed_drop();
        return dropped;
    }
    dropped.was_tracked = untrack_block(ptr, &dropped.record);
    leave_hook(*slot);
    return dropped;
}

void put_back_record(const void* ptr, std::size_t size, const DroppedRecord& dropped) {
    HookSlot* const slot = dropped.was_tracked ? try_enter_hook() : nullptr;
    if (slot != nullptr) {
        const core::AllocRecord& record = dropped.record;
        track_block(ptr, size, record.stack_id, record.kind, record.heap_id);
        leave_hook(*slot);
    }
}

void note_missed_drop() { missed_drop = true; }

bool has_missed_drop() { return missed_drop; }

ReleaseInProgress::ReleaseInProgress(const void* block) { block_in_release = block; }

ReleaseInProgress::~ReleaseInProgress() { block_in_release = nullptr; }

}  // namespace mlt::runtime
