#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>

#include "core/block_kind.h"
#include "core/error_log.h"
#include "core/ptr_table.h"
#include "new/new_layer.h"

namespace mlt::runtime {

// Runs in DllMain.
void init_release_check(HMODULE self_module);

// How the block must really be given back; skip means freeing it would corrupt the heap.
enum class ReleaseAction { plain_free, aligned_free, skip };

struct ReleaseCheck {
    ReleaseAction action;
    // Start of the block, which differs from the freed address for an array with a cookie.
    void* block;
    bool was_tracked;
    core::AllocRecord record;
    // Set when the record was here instead of at the freed address.
    const void* plain_block = nullptr;
};

// Untracks the block and logs a wrong release. Needs an entered ReentryGuard and a non-null ptr.
ReleaseCheck check_release(void* ptr, core::ReleaseForm form, const CrtHeap& heap,
                           const void* caller);
// The same for a block given to HeapFree or HeapReAlloc. Skips only calls that Windows would fail;
// the block then stays tracked, and was_tracked is false.
ReleaseCheck check_heap_release(void* ptr, core::ReleaseForm form, HANDLE heap, DWORD flags,
                                const void* caller);
// The same check for a resize that cannot move the block, whose record stays. False when Windows
// would fail the call.
bool check_heap_resize(const void* ptr, HANDLE heap, DWORD flags, const void* caller);
// Checks, then frees the block the way it was allocated.
void release_block(void* ptr, core::ReleaseForm form, const CrtHeap& heap, const void* caller);

// After this, blocks may carry the wrong kind; returns true only the first time.
bool note_layer_mismatch();

struct ErrorCounts {
    std::size_t listed;
    std::uint64_t total;
    std::uint64_t dropped;
};

ErrorCounts error_counts();
bool copy_error(std::size_t index, core::MemoryError& error);

}  // namespace mlt::runtime
