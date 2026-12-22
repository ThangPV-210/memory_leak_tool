#include "new/new_layer.h"

#include <atomic>

#include "core/block_kind.h"
#include "runtime/capture.h"
#include "runtime/hook_guard.h"
#include "runtime/registry.h"
#include "runtime/release_check.h"
#include "runtime/report.h"
#include "runtime/runtime.h"

namespace {

using mlt::core::BlockKind;
using mlt::core::ReleaseForm;

constexpr BlockKind block_kinds[] = {BlockKind::new_scalar, BlockKind::new_array,
                                     BlockKind::aligned_new_scalar, BlockKind::aligned_new_array};
constexpr ReleaseForm release_forms[] = {ReleaseForm::delete_scalar, ReleaseForm::delete_array,
                                         ReleaseForm::aligned_delete_scalar,
                                         ReleaseForm::aligned_delete_array};

std::atomic<bool> version_warned{false};

bool is_supported(const mlt::CrtHeap& heap) {
    if (heap.version == mlt::new_layer_version) {
        return true;
    }
    if (!version_warned.exchange(true)) {
        mlt::runtime::write_stderr(
            "[mlt] mlt_new.cpp and mlt.dll have different versions; new and delete are tracked as "
            "malloc and free\n");
    }
    return false;
}

}  // namespace

// The guard makes the CRT hooks pass through, so the block is recorded once, with its new kind.
extern "C" void* mlt_new_allocate(mlt::NewKind kind, std::size_t size, std::size_t alignment,
                                  const mlt::CrtHeap* heap, const void* caller) noexcept(false) {
    if (!is_supported(*heap)) {
        return heap->allocate(size, alignment);
    }
    const mlt::runtime::HookGuard guard;
    void* const ptr = heap->allocate(size, alignment);
    if (ptr != nullptr && guard.entered() && mlt::runtime::runtime_state().is_active) {
        mlt::runtime::track_block(ptr, size, mlt::runtime::capture_stack(caller),
                                  block_kinds[static_cast<int>(kind)]);
    }
    return ptr;
}

extern "C" void mlt_new_release(mlt::NewKind kind, void* ptr, const mlt::CrtHeap* heap,
                                const void* caller) {
    const ReleaseForm form = release_forms[static_cast<int>(kind)];
    if (!is_supported(*heap)) {
        mlt::core::is_aligned(form) ? heap->aligned_free(ptr) : heap->free(ptr);
        return;
    }
    const mlt::runtime::HookGuard guard;
    if (guard.entered() && mlt::runtime::runtime_state().is_active) {
        mlt::runtime::release_block(ptr, form, *heap, caller);
    } else if (mlt::core::is_aligned(form)) {
        heap->aligned_free(ptr);
    } else {
        heap->free(ptr);
    }
}
