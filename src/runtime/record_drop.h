#pragma once

#include <cstddef>

#include "core/ptr_table.h"

namespace mlt::runtime {

// What the hooks in Windows DLLs do: they keep the records right, but never check, skip or hold
// a call. The calling thread may own a lock the exit needs, so none of this waits at the gate.
struct DroppedRecord {
    bool was_tracked;
    core::AllocRecord record;
};

// Call before the real release: once the block is freed, another thread may reuse its address.
DroppedRecord drop_record(const void* ptr);
// Tracks a block again after a realloc, with the stack and kind it had.
void put_back_record(const void* ptr, std::size_t size, const DroppedRecord& dropped);
// For a release that leaves the records alone; call before it frees anything.
void note_missed_drop();
// True once a record may have outlived its block that way.
bool has_missed_drop();

// Spares the HeapFree inside the CRT's free a second lookup of a block that has no record left.
class ReleaseInProgress {
public:
    explicit ReleaseInProgress(const void* block);
    ~ReleaseInProgress();
    ReleaseInProgress(const ReleaseInProgress&) = delete;
    ReleaseInProgress& operator=(const ReleaseInProgress&) = delete;
};

}  // namespace mlt::runtime
