#include "runtime/heap_hooks.h"

#include <windows.h>

#include <intrin.h>

#include <iterator>

#include "core/block_kind.h"
#include "runtime/capture.h"
#include "runtime/heap_ids.h"
#include "runtime/hook_guard.h"
#include "runtime/registry.h"
#include "runtime/release_check.h"

namespace mlt::runtime {

namespace {

using HeapAllocFn = void*(WINAPI*)(HANDLE, DWORD, SIZE_T);
using HeapReAllocFn = void*(WINAPI*)(HANDLE, DWORD, void*, SIZE_T);
using HeapFreeFn = BOOL(WINAPI*)(HANDLE, DWORD, void*);
// Pointer-sized, because RtlDestroyHeap returns a pointer, null on success.
using HeapDestroyFn = std::uintptr_t(WINAPI*)(HANDLE);

struct HeapProvider {
    const wchar_t* module;
    const char* allocate;
    const char* reallocate;
    const char* free;
    const char* destroy;
    bool destroy_returns_null;
};

// The import table may hold the address in kernel32, in kernelbase or, once forwarded, in ntdll.
constexpr HeapProvider providers[] = {
    {L"kernel32.dll", "HeapAlloc", "HeapReAlloc", "HeapFree", "HeapDestroy", false},
    {L"kernelbase.dll", "HeapAlloc", "HeapReAlloc", "HeapFree", "HeapDestroy", false},
    {L"ntdll.dll", "RtlAllocateHeap", "RtlReAllocateHeap", "RtlFreeHeap", "RtlDestroyHeap", true},
};
static_assert(std::size(providers) == heap_provider_count);

struct HeapFunctions {
    HeapAllocFn allocate;
    HeapReAllocFn reallocate;
    HeapFreeFn free;
    HeapDestroyFn destroy;
};

HeapFunctions real_heap[heap_provider_count];

template <std::size_t provider>
void* WINAPI hooked_heap_alloc(HANDLE heap, DWORD flags, SIZE_T size) {
    const HeapAllocFn real_alloc = real_heap[provider].allocate;
    if (is_private_heap(heap)) {
        return real_alloc(heap, flags, size);
    }
    const HookCall call = open_hook();
    void* ptr = nullptr;
    __try {
        // Raises instead of returning null with HEAP_GENERATE_EXCEPTIONS.
        ptr = real_alloc(heap, flags, size);
        if (call.entered && ptr != nullptr) {
            track_block(ptr, size, capture_stack(), core::BlockKind::heap_block, heap_id_of(heap));
        }
    } __finally {
        close_hook(call);
    }
    return ptr;
}

// A nested call only drops the record.
ReleaseCheck begin_heap_release(const HookCall& call, void* ptr, core::ReleaseForm form,
                                HANDLE heap, DWORD flags, const void* caller) {
    if (call.entered) {
        return check_heap_release(ptr, form, heap, flags, caller);
    }
    ReleaseCheck check{ReleaseAction::plain_free, ptr, false, {}};
    check.was_tracked = untrack_block(ptr, &check.record);
    return check;
}

// Keeps the kind, so free still matches a malloc block that was resized here.
void track_resized(void* ptr, std::size_t size, const core::AllocRecord& old_record, HANDLE heap) {
    const bool is_heap_block = old_record.kind == core::BlockKind::heap_block;
    track_block(ptr, size, capture_stack(), old_record.kind,
                is_heap_block ? heap_id_of(heap) : core::unknown_heap_id);
}

template <std::size_t provider>
void* WINAPI hooked_heap_realloc(HANDLE heap, DWORD flags, void* ptr, SIZE_T size) {
    const HeapReAllocFn real_realloc = real_heap[provider].reallocate;
    if (ptr == nullptr || is_private_heap(heap)) {
        return real_realloc(heap, flags, ptr, size);
    }
    const void* const caller = _ReturnAddress();
    const HookCall call = open_hook();
    ReleaseCheck old_block{};
    void* moved = nullptr;
    __try {
        // Untrack first: once the old block is freed, another thread may reuse its address.
        old_block = begin_heap_release(call, ptr, core::ReleaseForm::heap_realloc_call, heap, flags,
                                       caller);
        if (old_block.action == ReleaseAction::skip) {
            SetLastError(ERROR_INVALID_PARAMETER);
        } else {
            moved = real_realloc(heap, flags, ptr, size);
        }
        // A block that was not tracked may belong to code that frees it unseen.
        if (moved != nullptr && call.entered && old_block.was_tracked) {
            track_resized(moved, size, old_block.record, heap);
        }
    } __finally {
        // The old block survives a call that failed or raised.
        if (moved == nullptr && old_block.was_tracked) {
            const core::AllocRecord& record = old_block.record;
            track_block(ptr, record.size, record.stack_id, record.kind, record.heap_id);
        }
        close_hook(call);
    }
    return moved;
}

template <std::size_t provider>
BOOL WINAPI hooked_heap_free(HANDLE heap, DWORD flags, void* ptr) {
    const HeapFreeFn real_free = real_heap[provider].free;
    if (ptr == nullptr || is_private_heap(heap)) {
        return real_free(heap, flags, ptr);
    }
    const void* const caller = _ReturnAddress();
    const HookCall call = open_hook();
    BOOL freed = FALSE;
    __try {
        const ReleaseCheck check =
            begin_heap_release(call, ptr, core::ReleaseForm::heap_free_call, heap, flags, caller);
        if (check.action == ReleaseAction::skip) {
            SetLastError(ERROR_INVALID_PARAMETER);
        } else {
            freed = real_free(heap, flags, ptr);
        }
    } __finally {
        close_hook(call);
    }
    return freed;
}

template <std::size_t provider>
std::uintptr_t WINAPI hooked_heap_destroy(HANDLE heap) {
    const HeapDestroyFn real_destroy = real_heap[provider].destroy;
    const HookCall call = open_hook();
    const bool retired = begin_heap_destroy(heap);
    bool destroyed = false;
    std::uintptr_t result = 0;
    __try {
        // Raises for a handle that is no heap or no longer one.
        result = real_destroy(heap);
        // BOOL leaves the upper half of the register undefined.
        destroyed = providers[provider].destroy_returns_null ? result == 0
                                                             : static_cast<BOOL>(result) != FALSE;
    } __finally {
        if (retired) {
            end_heap_destroy(heap, destroyed);
        }
        close_hook(call);
    }
    return result;
}

template <std::size_t provider>
bool resolve_provider() {
    constexpr HeapProvider names = providers[provider];
    const HMODULE module = GetModuleHandleW(names.module);
    if (module == nullptr) {
        return false;
    }
    HeapFunctions& real = real_heap[provider];
    real.allocate = reinterpret_cast<HeapAllocFn>(GetProcAddress(module, names.allocate));
    real.reallocate = reinterpret_cast<HeapReAllocFn>(GetProcAddress(module, names.reallocate));
    real.free = reinterpret_cast<HeapFreeFn>(GetProcAddress(module, names.free));
    real.destroy = reinterpret_cast<HeapDestroyFn>(GetProcAddress(module, names.destroy));
    return real.allocate != nullptr && real.reallocate != nullptr && real.free != nullptr &&
           real.destroy != nullptr;
}

template <class Function>
Replacement make_replacement(Function original, Function hook, HookKind kind) {
    return {reinterpret_cast<void*>(original), reinterpret_cast<void*>(hook), kind};
}

template <std::size_t provider>
void add_release_hooks(Replacement* out, std::size_t& count) {
    const HeapFunctions& real = real_heap[provider];
    out[count++] = make_replacement(real.reallocate, &hooked_heap_realloc<provider>,
                                    HookKind::heap_api_release);
    out[count++] =
        make_replacement(real.free, &hooked_heap_free<provider>, HookKind::heap_api_release);
    out[count++] =
        make_replacement(real.destroy, &hooked_heap_destroy<provider>, HookKind::heap_api_release);
}

template <std::size_t provider>
void add_allocate_hook(Replacement* out, std::size_t& count) {
    out[count++] = make_replacement(real_heap[provider].allocate, &hooked_heap_alloc<provider>,
                                    HookKind::heap_api_allocate);
}

}  // namespace

std::size_t resolve_heap_hooks(Replacement (&out)[max_heap_replacements],
                               std::size_t& release_count) {
    std::size_t count = 0;
    release_count = 0;
    // All or nothing: a forwarded HeapAlloc must not be hooked without the HeapFree beside it.
    if (!resolve_provider<0>() || !resolve_provider<1>() || !resolve_provider<2>()) {
        return 0;
    }
    add_release_hooks<0>(out, count);
    add_release_hooks<1>(out, count);
    add_release_hooks<2>(out, count);
    release_count = count;
    add_allocate_hook<0>(out, count);
    add_allocate_hook<1>(out, count);
    add_allocate_hook<2>(out, count);
    return count;
}

}  // namespace mlt::runtime
