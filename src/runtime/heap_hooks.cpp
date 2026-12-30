#include "runtime/heap_hooks.h"

#include <windows.h>

#include <intrin.h>

#include <atomic>
#include <iterator>

#include "core/block_kind.h"
#include "core/stack_depot.h"
#include "core/thread_locals.h"
#include "runtime/capture.h"
#include "runtime/heap_ids.h"
#include "runtime/hook_guard.h"
#include "runtime/record_drop.h"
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

using HeapValidateFn = BOOL(WINAPI*)(HANDLE, DWORD, const void*);
using HeapSizeFn = SIZE_T(WINAPI*)(HANDLE, DWORD, const void*);
using FlsFreeFn = BOOL(WINAPI*)(DWORD);
using DeleteLockFn = void(WINAPI*)(CRITICAL_SECTION*);

struct ClosingCrtFunctions {
    HeapValidateFn validate;
    HeapSizeFn size;
    FlsFreeFn fls_free;
    DeleteLockFn delete_lock;
};

// Only kernel32 and kernelbase export these names.
constexpr std::size_t closing_crt_provider_count = 2;
ClosingCrtFunctions real_closing_crt[closing_crt_provider_count];
std::atomic<bool> exe_crt_is_closing{false};

HeapFunctions real_heap[heap_provider_count];
bool heap_functions_resolved = false;

// ucrt heap/heap_handle.cpp: __acrt_initialize_heap takes GetProcessHeap(), and in a debug build
// __acrt_uninitialize_heap clears the handle while other threads still run.
HANDLE heap_of_closing_crt(HANDLE heap) {
    return heap == nullptr && exe_crt_is_closing ? GetProcessHeap() : heap;
}

template <std::size_t provider>
BOOL WINAPI hooked_heap_validate(HANDLE heap, DWORD flags, const void* ptr) {
    return real_closing_crt[provider].validate(heap_of_closing_crt(heap), flags, ptr);
}

template <std::size_t provider>
SIZE_T WINAPI hooked_heap_size(HANDLE heap, DWORD flags, const void* ptr) {
    return real_closing_crt[provider].size(heap_of_closing_crt(heap), flags, ptr);
}

// ucrt internal/initialization.cpp: __acrt_uninitialize_ptd calls this right before the heap goes.
// Until then a null heap is a bug of the program, and must fail as it does without mlt.
template <std::size_t provider>
BOOL WINAPI hooked_fls_free(DWORD index) {
    exe_crt_is_closing = true;
    return real_closing_crt[provider].fls_free(index);
}

// ucrt internal/locks.cpp: __acrt_uninitialize_locks deletes locks that other threads still use.
// Windows takes them back when the process ends.
template <std::size_t provider>
void WINAPI hooked_delete_lock(CRITICAL_SECTION* lock) {
    if (!exe_crt_is_closing) {
        real_closing_crt[provider].delete_lock(lock);
    }
}

template <std::size_t provider>
bool was_destroyed(std::uintptr_t result) {
    // BOOL leaves the upper half of the register undefined.
    return providers[provider].destroy_returns_null ? result == 0
                                                    : static_cast<BOOL>(result) != FALSE;
}

// The _expand of a static CRT makes such calls.
bool keeps_address(DWORD flags) { return (flags & HEAP_REALLOC_IN_PLACE_ONLY) != 0; }

// The block of a late HeapFree, whose own call of RtlFreeHeap is hooked too.
thread_local const void* late_freed_ptr = nullptr;

template <std::size_t provider>
BOOL late_heap_free(HANDLE heap, DWORD flags, void* ptr) {
    late_freed_ptr = ptr;
    BOOL freed = FALSE;
    // A return in here would unwind, which takes a lock of ntdll that the exit needs.
    __try {
        freed = real_heap[provider].free(heap, flags, ptr);
    } __finally {
        late_freed_ptr = nullptr;
    }
    return freed;
}

template <std::size_t provider>
BOOL WINAPI heap_free_dropping_record(HANDLE heap, DWORD flags, void* ptr) {
    // Checked first: mlt frees its own blocks while it holds its locks.
    if (is_private_heap(heap)) {
        return real_heap[provider].free(heap, flags, ptr);
    }
    // The gate comes first, so that a call before the exit pays nothing for this.
    const bool is_logged = record_gate_thread_id != 0 && core::has_thread_locals() &&
                           ptr != nullptr && late_freed_ptr == ptr;
    if (!is_logged && drop_record(ptr) && core::has_thread_locals()) {
        return late_heap_free<provider>(heap, flags, ptr);
    }
    return real_heap[provider].free(heap, flags, ptr);
}

template <std::size_t provider>
void* WINAPI heap_realloc_moving_record(HANDLE heap, DWORD flags, void* ptr, SIZE_T size) {
    const HeapReAllocFn real_realloc = real_heap[provider].reallocate;
    if (is_private_heap(heap)) {
        return real_realloc(heap, flags, ptr, size);
    }
    if (keeps_address(flags)) {
        void* const resized = real_realloc(heap, flags, ptr, size);
        if (resized != nullptr) {
            note_resized_in_place(ptr, size);
        }
        return resized;
    }
    const ResizedBlock old_block = begin_resize(ptr);
    void* moved = nullptr;
    __try {
        moved = real_realloc(heap, flags, ptr, size);
    } __finally {
        // Runs for a call that raised too.
        end_resize(old_block, ptr, moved, size);
    }
    return moved;
}

template <std::size_t provider>
std::uintptr_t WINAPI heap_destroy_dropping_records(HANDLE heap) {
    HookSlot* slot = try_enter_hook();
    bool is_retired = false;
    if (slot != nullptr) {
        is_retired = begin_heap_destroy(heap);
        leave_record_hook(*slot);
    } else if (heap != GetProcessHeap()) {
        // Windows refuses to destroy the process heap, so its blocks stay.
        late_drops.add_heap(heap, core::LateDropState::heap_dying);
    }
    bool destroyed = false;
    std::uintptr_t result = 0;
    __try {
        // Raises for a handle that is no heap or no longer one.
        result = real_heap[provider].destroy(heap);
        destroyed = was_destroyed<provider>(result);
    } __finally {
        if (is_retired) {
            // The gate may have closed during the real call.
            slot = try_enter_hook();
            if (slot == nullptr) {
                late_drops.add_heap(heap, destroyed ? core::LateDropState::heap_destroyed
                                                    : core::LateDropState::heap_kept);
            } else {
                end_heap_destroy(heap, destroyed);
                leave_record_hook(*slot);
            }
        }
    }
    return result;
}

// Not logged as a change: the block gets no record.
template <std::size_t provider>
void* late_heap_alloc(HANDLE heap, DWORD flags, SIZE_T size) {
    void* const ptr = real_heap[provider].allocate(heap, flags, size);
    if (ptr != nullptr) {
        late_drops.add_alloc(ptr);
    }
    return ptr;
}

template <std::size_t provider>
void* late_heap_realloc(HANDLE heap, DWORD flags, void* ptr, SIZE_T size) {
    if (!late_drops.take_alloc(ptr)) {
        return heap_realloc_moving_record<provider>(heap, flags, ptr, size);
    }
    void* const moved = real_heap[provider].reallocate(heap, flags, ptr, size);
    late_drops.add_alloc(moved != nullptr ? moved : ptr);
    return moved;
}

// False when the call is late, see try_open_hook.
template <GateMode mode>
bool open_heap_hook(HookCall& call) {
    if constexpr (mode == GateMode::pass) {
        return try_open_hook(call);
    } else {
        call = open_hook();
        return true;
    }
}

template <GateMode mode>
void close_heap_hook(const HookCall& call) {
    if constexpr (mode == GateMode::pass) {
        close_passing_hook(call);
    } else {
        close_hook(call);
    }
}

template <std::size_t provider, GateMode mode>
void* WINAPI hooked_heap_alloc(HANDLE heap, DWORD flags, SIZE_T size) {
    if constexpr (mode == GateMode::pass) {
        heap = heap_of_closing_crt(heap);
    }
    const HeapAllocFn real_alloc = real_heap[provider].allocate;
    if (is_private_heap(heap)) {
        return real_alloc(heap, flags, size);
    }
    HookCall call{};
    if (!open_heap_hook<mode>(call)) {
        return late_heap_alloc<provider>(heap, flags, size);
    }
    void* ptr = nullptr;
    __try {
        // Raises instead of returning null with HEAP_GENERATE_EXCEPTIONS.
        ptr = real_alloc(heap, flags, size);
        if (call.entered && ptr != nullptr) {
            // First, or a new heap at an old address could get the number of the destroyed one.
            apply_late_drops();
            track_block(ptr, size, capture_stack(), core::BlockKind::heap_block, heap_id_of(heap));
        }
    } __finally {
        close_heap_hook<mode>(call);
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
void* resize_in_place(const HookCall& call, HANDLE heap, DWORD flags, void* ptr, SIZE_T size,
                      const void* caller) {
    if (call.entered && !check_heap_resize(ptr, heap, flags, caller)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return nullptr;
    }
    void* const resized = real_heap[provider].reallocate(heap, flags, ptr, size);
    if (resized != nullptr) {
        update_resized(ptr, size, call.entered ? capture_stack() : core::invalid_stack_id);
    }
    return resized;
}

template <std::size_t provider, GateMode mode>
void* WINAPI hooked_heap_realloc(HANDLE heap, DWORD flags, void* ptr, SIZE_T size) {
    if constexpr (mode == GateMode::pass) {
        heap = heap_of_closing_crt(heap);
    }
    const HeapReAllocFn real_realloc = real_heap[provider].reallocate;
    if (ptr == nullptr || is_private_heap(heap)) {
        return real_realloc(heap, flags, ptr, size);
    }
    const void* const caller = _ReturnAddress();
    HookCall call{};
    if (!open_heap_hook<mode>(call)) {
        return late_heap_realloc<provider>(heap, flags, ptr, size);
    }
    ReleaseCheck old_block{};
    void* moved = nullptr;
    __try {
        if (keeps_address(flags)) {
            moved = resize_in_place<provider>(call, heap, flags, ptr, size, caller);
            __leave;
        }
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
        close_heap_hook<mode>(call);
    }
    return moved;
}

template <std::size_t provider, GateMode mode>
BOOL WINAPI hooked_heap_free(HANDLE heap, DWORD flags, void* ptr) {
    if constexpr (mode == GateMode::pass) {
        heap = heap_of_closing_crt(heap);
    }
    const HeapFreeFn real_free = real_heap[provider].free;
    if (ptr == nullptr || is_private_heap(heap)) {
        return real_free(heap, flags, ptr);
    }
    const void* const caller = _ReturnAddress();
    HookCall call{};
    if (!open_heap_hook<mode>(call)) {
        return heap_free_dropping_record<provider>(heap, flags, ptr);
    }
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
        close_heap_hook<mode>(call);
    }
    return freed;
}

template <std::size_t provider, GateMode mode>
std::uintptr_t WINAPI hooked_heap_destroy(HANDLE heap) {
    HookCall call{};
    if (!open_heap_hook<mode>(call)) {
        return heap_destroy_dropping_records<provider>(heap);
    }
    const bool is_retired = begin_heap_destroy(heap);
    bool destroyed = false;
    std::uintptr_t result = 0;
    __try {
        // Raises for a handle that is no heap or no longer one.
        result = real_heap[provider].destroy(heap);
        destroyed = was_destroyed<provider>(result);
    } __finally {
        if (is_retired) {
            end_heap_destroy(heap, destroyed);
        }
        close_heap_hook<mode>(call);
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

template <std::size_t provider, GateMode mode>
void add_release_hooks(Replacement* out, std::size_t& count) {
    const HeapFunctions& real = real_heap[provider];
    out[count++] = make_replacement(real.reallocate, &hooked_heap_realloc<provider, mode>,
                                    HookKind::heap_api_release);
    out[count++] =
        make_replacement(real.free, &hooked_heap_free<provider, mode>, HookKind::heap_api_release);
    out[count++] = make_replacement(real.destroy, &hooked_heap_destroy<provider, mode>,
                                    HookKind::heap_api_release);
}

template <std::size_t provider>
void add_record_drops(Replacement* out, std::size_t& count) {
    const HeapFunctions& real = real_heap[provider];
    out[count++] = make_replacement(real.reallocate, &heap_realloc_moving_record<provider>,
                                    HookKind::heap_api_release);
    out[count++] = make_replacement(real.free, &heap_free_dropping_record<provider>,
                                    HookKind::heap_api_release);
    out[count++] = make_replacement(real.destroy, &heap_destroy_dropping_records<provider>,
                                    HookKind::heap_api_release);
}

template <std::size_t provider>
bool resolve_closing_crt_provider() {
    const HMODULE module = GetModuleHandleW(providers[provider].module);
    ClosingCrtFunctions& real = real_closing_crt[provider];
    real.validate = reinterpret_cast<HeapValidateFn>(GetProcAddress(module, "HeapValidate"));
    real.size = reinterpret_cast<HeapSizeFn>(GetProcAddress(module, "HeapSize"));
    real.fls_free = reinterpret_cast<FlsFreeFn>(GetProcAddress(module, "FlsFree"));
    real.delete_lock =
        reinterpret_cast<DeleteLockFn>(GetProcAddress(module, "DeleteCriticalSection"));
    return real.validate != nullptr && real.size != nullptr && real.fls_free != nullptr &&
           real.delete_lock != nullptr;
}

template <std::size_t provider>
void add_closing_crt_hooks(Replacement* out, std::size_t& count) {
    const ClosingCrtFunctions& real = real_closing_crt[provider];
    out[count++] =
        make_replacement(real.validate, &hooked_heap_validate<provider>, HookKind::closing_crt);
    out[count++] = make_replacement(real.size, &hooked_heap_size<provider>, HookKind::closing_crt);
    out[count++] =
        make_replacement(real.delete_lock, &hooked_delete_lock<provider>, HookKind::closing_crt);
}

template <std::size_t provider>
void add_fls_free_hook(Replacement* out, std::size_t& count) {
    out[count++] = make_replacement(real_closing_crt[provider].fls_free, &hooked_fls_free<provider>,
                                    HookKind::closing_exe_crt);
}

template <std::size_t provider, GateMode mode>
void add_allocate_hook(Replacement* out, std::size_t& count) {
    out[count++] =
        make_replacement(real_heap[provider].allocate, &hooked_heap_alloc<provider, mode>,
                         HookKind::heap_api_allocate);
}

template <GateMode mode>
std::size_t add_heap_hooks(Replacement* out) {
    std::size_t count = 0;
    add_release_hooks<0, mode>(out, count);
    add_release_hooks<1, mode>(out, count);
    add_release_hooks<2, mode>(out, count);
    add_allocate_hook<0, mode>(out, count);
    add_allocate_hook<1, mode>(out, count);
    add_allocate_hook<2, mode>(out, count);
    return count;
}

}  // namespace

thread_local bool local_inside_passing_hook = false;
bool last_thread_inside_passing_hook = false;

std::size_t resolve_heap_hooks(Replacement (&out)[max_heap_replacements], GateMode mode) {
    // All or nothing: a forwarded HeapAlloc must not be hooked without the HeapFree beside it.
    if (!resolve_provider<0>() || !resolve_provider<1>() || !resolve_provider<2>()) {
        return 0;
    }
    heap_functions_resolved = true;
    return mode == GateMode::pass ? add_heap_hooks<GateMode::pass>(out)
                                  : add_heap_hooks<GateMode::hold>(out);
}

std::size_t resolve_closing_crt_hooks(Replacement (&out)[max_closing_crt_hooks]) {
    if (!heap_functions_resolved || !resolve_closing_crt_provider<0>() ||
        !resolve_closing_crt_provider<1>()) {
        return 0;
    }
    std::size_t count = 0;
    add_closing_crt_hooks<0>(out, count);
    add_closing_crt_hooks<1>(out, count);
    add_fls_free_hook<0>(out, count);
    add_fls_free_hook<1>(out, count);
    return count;
}

std::size_t resolve_heap_record_drops(Replacement (&out)[max_heap_record_drops]) {
    std::size_t count = 0;
    if (heap_functions_resolved) {
        add_record_drops<0>(out, count);
        add_record_drops<1>(out, count);
        add_record_drops<2>(out, count);
    }
    return count;
}

}  // namespace mlt::runtime
