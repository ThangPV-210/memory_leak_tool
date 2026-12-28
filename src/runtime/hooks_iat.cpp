#include "runtime/hooks_iat.h"

#include <psapi.h>

#include <corecrt_startup.h>
#include <crtdbg.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string_view>
#include <type_traits>
#include <utility>

#include "core/ptr_table.h"
#include "runtime/capture.h"
#include "runtime/debug_output.h"
#include "runtime/dll_notification.h"
#include "runtime/exit_gate.h"
#include "runtime/heap_hooks.h"
#include "runtime/hook_guard.h"
#include "runtime/iat_patch.h"
#include "runtime/record_drop.h"
#include "runtime/registry.h"
#include "runtime/release_check.h"
#include "runtime/report.h"
#include "runtime/runtime.h"
#include "runtime/static_crt.h"
#include "runtime/static_modules.h"

namespace mlt::runtime {

namespace {

using MallocFn = void*(__cdecl*)(std::size_t);
using CallocFn = void*(__cdecl*)(std::size_t, std::size_t);
using ReallocFn = void*(__cdecl*)(void*, std::size_t);
using FreeFn = void(__cdecl*)(void*);
using AlignedMallocFn = void*(__cdecl*)(std::size_t, std::size_t);
using MsizeFn = std::size_t(__cdecl*)(void*);
using FreeDbgFn = void(__cdecl*)(void*, int);
using RecallocFn = void*(__cdecl*)(void*, std::size_t, std::size_t);
using AlignedReallocFn = void*(__cdecl*)(void*, std::size_t, std::size_t);
using AlignedRecallocFn = void*(__cdecl*)(void*, std::size_t, std::size_t, std::size_t);
using AlignedOffsetMallocFn = void*(__cdecl*)(std::size_t, std::size_t, std::size_t);
using AlignedOffsetReallocFn = void*(__cdecl*)(void*, std::size_t, std::size_t, std::size_t);
using AlignedOffsetRecallocFn = void*(__cdecl*)(void*, std::size_t, std::size_t, std::size_t,
                                                std::size_t);
template <class Character>
using DupFn = Character*(__cdecl*)(const Character*);
template <class Character>
using DupenvFn = errno_t(__cdecl*)(Character**, std::size_t*, const Character*);
using MallocDbgFn = void*(__cdecl*)(std::size_t, int, const char*, int);
using CallocDbgFn = void*(__cdecl*)(std::size_t, std::size_t, int, const char*, int);
using ReallocDbgFn = void*(__cdecl*)(void*, std::size_t, int, const char*, int);
using RecallocDbgFn = void*(__cdecl*)(void*, std::size_t, std::size_t, int, const char*, int);
using AlignedMallocDbgFn = void*(__cdecl*)(std::size_t, std::size_t, const char*, int);
using AlignedReallocDbgFn = void*(__cdecl*)(void*, std::size_t, std::size_t, const char*, int);
using AlignedRecallocDbgFn = void*(__cdecl*)(void*, std::size_t, std::size_t, std::size_t,
                                             const char*, int);
using AlignedOffsetMallocDbgFn = void*(__cdecl*)(std::size_t, std::size_t, std::size_t, const char*,
                                                 int);
using AlignedOffsetReallocDbgFn = void*(__cdecl*)(void*, std::size_t, std::size_t, std::size_t,
                                                  const char*, int);
using AlignedOffsetRecallocDbgFn = void*(__cdecl*)(void*, std::size_t, std::size_t, std::size_t,
                                                   std::size_t, const char*, int);
template <class Character>
using DupDbgFn = Character*(__cdecl*)(const Character*, int, const char*, int);
template <class Character>
using DupenvDbgFn = errno_t(__cdecl*)(Character**, std::size_t*, const Character*, int, const char*,
                                      int);
using IsValidPointerFn = int(__cdecl*)(const void*);
using ExecuteOnexitFn = int(__cdecl*)(_onexit_table_t*);
using InittermFn = void(__cdecl*)(_PVFV*, _PVFV*);
using ExitFn = void(__cdecl*)(int);
using ExitProcessFn = void(WINAPI*)(UINT);

// One hook set per CRT, so every block goes back to the heap it came from.
constexpr const wchar_t* crt_module_names[] = {L"ucrtbase.dll", L"ucrtbased.dll"};
constexpr std::size_t crt_count = std::size(crt_module_names);
constexpr std::size_t hooks_per_crt = 42;
constexpr std::size_t max_crt_replacements = crt_count * hooks_per_crt;
// ExitProcess is the one that belongs to neither group.
constexpr std::size_t max_replacements = max_crt_replacements + max_heap_replacements + 1;
constexpr std::size_t record_drops_per_crt = 8;
constexpr std::size_t max_record_drops = crt_count * record_drops_per_crt + max_heap_record_drops;
constexpr std::size_t max_patched_slots = 1024;
constexpr DWORD max_module_count = 1024;
constexpr DWORD max_path_length = 1024;
// UTF-8 takes at most 3 bytes per UTF-16 unit.
constexpr std::size_t utf8_path_capacity = max_path_length * 3;
constexpr std::string_view unknown_module = "<unknown module>";

struct CrtFunctions {
    MallocFn malloc;
    CallocFn calloc;
    ReallocFn realloc;
    FreeFn free;
    AlignedMallocFn aligned_malloc;
    FreeFn aligned_free;
    MsizeFn msize;
    FreeDbgFn free_dbg;
    ExecuteOnexitFn execute_onexit_table;
    ExitFn exit;
    ExitFn _exit;
    ExitFn c99_exit;
    ExitFn quick_exit;
    RecallocFn recalloc;
    ReallocFn expand;
    AlignedReallocFn aligned_realloc;
    AlignedRecallocFn aligned_recalloc;
    AlignedOffsetMallocFn aligned_offset_malloc;
    AlignedOffsetReallocFn aligned_offset_realloc;
    AlignedOffsetRecallocFn aligned_offset_recalloc;
    DupFn<char> strdup;
    DupFn<wchar_t> wcsdup;
    DupFn<char> mbsdup;
    DupenvFn<char> dupenv_s;
    DupenvFn<wchar_t> wdupenv_s;
    // Debug CRT only.
    MallocDbgFn malloc_dbg;
    CallocDbgFn calloc_dbg;
    ReallocDbgFn realloc_dbg;
    RecallocDbgFn recalloc_dbg;
    ReallocDbgFn expand_dbg;
    AlignedMallocDbgFn aligned_malloc_dbg;
    FreeFn aligned_free_dbg;
    AlignedReallocDbgFn aligned_realloc_dbg;
    AlignedRecallocDbgFn aligned_recalloc_dbg;
    AlignedOffsetMallocDbgFn aligned_offset_malloc_dbg;
    AlignedOffsetReallocDbgFn aligned_offset_realloc_dbg;
    AlignedOffsetRecallocDbgFn aligned_offset_recalloc_dbg;
    DupDbgFn<char> strdup_dbg;
    DupDbgFn<wchar_t> wcsdup_dbg;
    DupDbgFn<char> mbsdup_dbg;
    DupenvDbgFn<char> dupenv_s_dbg;
    DupenvDbgFn<wchar_t> wdupenv_s_dbg;
    // Never hooked; debug CRT only, checks a pointer without freeing it.
    IsValidPointerFn is_valid_pointer;
    // Never hooked; only tells which modules use the CRT's DLL startup.
    InittermFn initterm;
};

CrtFunctions real_crt[crt_count];
ExitProcessFn real_exit_process = nullptr;

// Everything below is only touched under patch_lock.
SRWLOCK patch_lock = SRWLOCK_INIT;
Replacement replacements[max_replacements];
std::size_t replacement_count = 0;
// How many come before the HeapAlloc hooks, which not every module gets.
std::size_t shared_replacement_count = 0;
// The same hooks for modules with a static CRT, except that the heap ones never hold a thread.
Replacement static_crt_replacements[max_replacements + max_closing_crt_hooks];
std::size_t static_crt_replacement_count = 0;
// With the hooks at the end that only the exe gets.
std::size_t static_crt_exe_replacement_count = 0;
// The hooks of Windows DLLs, which only keep the records right.
Replacement record_drops[max_record_drops];
std::size_t record_drop_count = 0;
std::size_t patched_slot_count = 0;
HMODULE loaded_modules[max_module_count];

// Written once, before any DLL notification.
wchar_t windows_dir[MAX_PATH];
UINT windows_dir_length = 0;
// Never cleared: such a DLL may have freed tracked blocks before it was unloaded.
std::atomic<bool> unhooked_dll_seen{false};

// User DLLs whose CRT has not run their global destructors yet.
SRWLOCK pending_lock = SRWLOCK_INIT;
HMODULE pending_modules[max_module_count];
std::size_t pending_count = 0;

void add_pending(HMODULE module) {
    AcquireSRWLockExclusive(&pending_lock);
    if (pending_count < max_module_count) {
        pending_modules[pending_count++] = module;
    }
    ReleaseSRWLockExclusive(&pending_lock);
}

// Returns false when the module was not pending.
bool remove_pending(HMODULE module, std::size_t& left_count) {
    AcquireSRWLockExclusive(&pending_lock);
    bool removed = false;
    for (std::size_t index = 0; index < pending_count && !removed; ++index) {
        if (pending_modules[index] == module) {
            pending_modules[index] = pending_modules[--pending_count];
            removed = true;
        }
    }
    left_count = pending_count;
    ReleaseSRWLockExclusive(&pending_lock);
    return removed;
}

HMODULE module_at(const void* address) {
    HMODULE module = nullptr;
    const DWORD flags =
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExW(flags, static_cast<LPCWSTR>(address), &module)) {
        return nullptr;
    }
    return module;
}

// The table lives in the image of the DLL whose atexit entries just ran.
void finish_pending(const _onexit_table_t* table) {
    const HMODULE module = module_at(table);
    std::size_t left_count = 0;
    if (module != nullptr && remove_pending(module, left_count) && left_count == 0) {
        on_dll_destructors_done();
    }
}

// Hooks hold the guard across the real call too, so a hook nested inside it only passes through.
void record_alloc(const HookGuard& guard, void* ptr, std::size_t size,
                  core::BlockKind kind = core::BlockKind::malloc_block) {
    if (guard.entered() && ptr != nullptr) {
        track_block(ptr, size, capture_stack(), kind);
    }
}

// False when the call only passes through.
// A nested free, such as one in a new handler, still drops its record, or it would go stale.
bool begin_release(const HookGuard& guard, const void* ptr) {
    if (ptr != nullptr && !guard.entered()) {
        untrack_block(ptr);
    }
    return guard.entered() && ptr != nullptr;
}

// A call that may move the block; frees tells that it releases the block instead.
struct ResizeCall {
    void* ptr;
    std::size_t size;
    bool frees;
    core::ReleaseForm form;
    const void* caller;
    bool is_crt_block = false;
};

template <class Resize>
void* nested_resize(const ResizeCall& call, Resize&& real_resize) {
    core::AllocRecord record{};
    const bool was_tracked = call.ptr != nullptr && untrack_block(call.ptr, &record);
    void* const moved = real_resize();
    if (moved == nullptr && was_tracked && !call.frees) {
        track_block(call.ptr, record.size, record.stack_id, record.kind, record.heap_id);
    }
    return moved;
}

// The debug arguments of a _dbg function; the others have none, and the aligned ones no block use.
constexpr int block_use_of() { return _NORMAL_BLOCK; }
constexpr int block_use_of(int block_use, const char*, int) { return block_use; }

// The STL keeps locale state in such blocks, and the CRT's own leak list leaves them out too.
constexpr bool is_crt_block(int block_use) { return _BLOCK_TYPE(block_use) == _CRT_BLOCK; }

template <std::size_t crt>
CrtHeap crt_heap() {
    const CrtFunctions& real = real_crt[crt];
    // The hooks allocate themselves, so allocate stays null.
    return {new_layer_version, nullptr,    real.free,
            real.aligned_free, real.msize, real.is_valid_pointer};
}

template <std::size_t crt>
void* __cdecl hooked_malloc(std::size_t size) {
    const HookGuard guard;
    void* ptr = real_crt[crt].malloc(size);
    record_alloc(guard, ptr, size);
    return ptr;
}

template <std::size_t crt>
void* __cdecl hooked_calloc(std::size_t count, std::size_t size) {
    const HookGuard guard;
    void* ptr = real_crt[crt].calloc(count, size);
    // A successful calloc means count * size did not overflow.
    record_alloc(guard, ptr, count * size);
    return ptr;
}

template <std::size_t crt, class Resize>
void* checked_resize(const ResizeCall& call, Resize&& real_resize) {
    const HookGuard guard;
    if (!guard.entered()) {
        return nested_resize(call, real_resize);
    }
    const bool aligned = core::is_aligned(call.form);
    const ReleaseAction expected_action =
        aligned ? ReleaseAction::aligned_free : ReleaseAction::plain_free;
    // Untrack first: once the call frees the old block, another thread may reuse its address.
    ReleaseCheck old_block{expected_action, nullptr, false, {}};
    if (call.ptr != nullptr) {
        old_block = check_release(call.ptr, call.form, crt_heap<crt>(), call.caller);
    }
    const core::AllocRecord& old_record = old_block.record;
    // When the CRT cannot resize this block, fail and leave it as it was.
    const bool can_resize = old_block.action == expected_action;
    void* const moved = can_resize ? real_resize() : nullptr;
    if (moved != nullptr) {
        if (!call.is_crt_block) {
            track_block(
                moved, call.size, capture_stack(),
                aligned ? core::BlockKind::aligned_malloc_block : core::BlockKind::malloc_block);
        }
    } else if (old_block.was_tracked && !(can_resize && call.frees)) {
        // A failed call leaves the old block alive.
        track_block(call.ptr, old_record.size, old_record.stack_id, old_record.kind,
                    old_record.heap_id);
    }
    return moved;
}

// The hooks below also serve the _dbg twin of their function, whose extra arguments come last.
template <std::size_t crt, auto original, class... Debug>
void* __cdecl hooked_realloc(void* ptr, std::size_t size, Debug... debug) {
    const ResizeCall call{ptr,
                          size,
                          size == 0,
                          core::ReleaseForm::realloc_call,
                          _ReturnAddress(),
                          is_crt_block(block_use_of(debug...))};
    return checked_resize<crt>(call,
                               [=] { return (real_crt[crt].*original)(ptr, size, debug...); });
}

template <std::size_t crt, auto original, class... Debug>
void* __cdecl hooked_recalloc(void* ptr, std::size_t count, std::size_t size, Debug... debug) {
    // A product that overflows fails and frees nothing.
    const ResizeCall call{ptr,
                          count * size,
                          count == 0 || size == 0,
                          core::ReleaseForm::realloc_call,
                          _ReturnAddress(),
                          is_crt_block(block_use_of(debug...))};
    return checked_resize<crt>(
        call, [=] { return (real_crt[crt].*original)(ptr, count, size, debug...); });
}

// Never moves or frees the block, so it stays what it was, such as a block of operator new.
template <std::size_t crt, auto original, class... Debug>
void* __cdecl hooked_expand(void* ptr, std::size_t size, Debug... debug) {
    const HookGuard guard;
    void* const resized = (real_crt[crt].*original)(ptr, size, debug...);
    if (resized != nullptr) {
        // Or the record of a block that a Windows DLL freed late could pass for this one.
        apply_late_drops();
        core::AllocRecord record{};
        // Replaced in one step, so no report misses the block.
        if (find_block(ptr, record)) {
            track_block(ptr, size, guard.entered() ? capture_stack() : record.stack_id, record.kind,
                        record.heap_id);
        }
    }
    return resized;
}

template <std::size_t crt>
void* __cdecl hooked_malloc_dbg(std::size_t size, int block_use, const char* file, int line) {
    const HookGuard guard;
    void* const ptr = real_crt[crt].malloc_dbg(size, block_use, file, line);
    if (!is_crt_block(block_use)) {
        record_alloc(guard, ptr, size, core::BlockKind::debug_malloc_block);
    }
    return ptr;
}

template <std::size_t crt>
void* __cdecl hooked_calloc_dbg(std::size_t count, std::size_t size, int block_use,
                                const char* file, int line) {
    const HookGuard guard;
    void* const ptr = real_crt[crt].calloc_dbg(count, size, block_use, file, line);
    if (!is_crt_block(block_use)) {
        record_alloc(guard, ptr, count * size);
    }
    return ptr;
}

template <std::size_t crt, auto original, class Character, class... Debug>
Character* __cdecl hooked_dup(const Character* text, Debug... debug) {
    const HookGuard guard;
    Character* const copy = (real_crt[crt].*original)(text, debug...);
    if (copy != nullptr && !is_crt_block(block_use_of(debug...))) {
        const std::size_t length = std::basic_string_view<Character>(copy).size();
        record_alloc(guard, copy, (length + 1) * sizeof(Character));
    }
    return copy;
}

template <std::size_t crt, auto original, class Character, class... Debug>
errno_t __cdecl hooked_dupenv(Character** buffer, std::size_t* count, const Character* name,
                              Debug... debug) {
    const HookGuard guard;
    std::size_t own_count = 0;
    std::size_t* const filled_count = count != nullptr ? count : &own_count;
    const errno_t result = (real_crt[crt].*original)(buffer, filled_count, name, debug...);
    // Success leaves null for a variable that does not exist.
    if (result == 0 && !is_crt_block(block_use_of(debug...))) {
        record_alloc(guard, *buffer, *filled_count * sizeof(Character));
    }
    return result;
}

template <std::size_t crt>
void __cdecl hooked_free(void* ptr) {
    const HookGuard guard;
    if (begin_release(guard, ptr)) {
        release_block(ptr, core::ReleaseForm::free_call, crt_heap<crt>(), _ReturnAddress());
    } else {
        real_crt[crt].free(ptr);
    }
}

template <std::size_t crt>
void* __cdecl hooked_aligned_malloc(std::size_t size, std::size_t alignment) {
    const HookGuard guard;
    void* ptr = real_crt[crt].aligned_malloc(size, alignment);
    record_alloc(guard, ptr, size, core::BlockKind::aligned_malloc_block);
    return ptr;
}

// Layout holds the alignment and, for some functions, the offset and the debug arguments.
template <std::size_t crt, auto original, class... Layout>
void* __cdecl hooked_aligned_alloc(std::size_t size, Layout... layout) {
    const HookGuard guard;
    void* const ptr = (real_crt[crt].*original)(size, layout...);
    record_alloc(guard, ptr, size, core::BlockKind::aligned_malloc_block);
    return ptr;
}

template <std::size_t crt, auto original, class... Layout>
void* __cdecl hooked_aligned_realloc(void* ptr, std::size_t size, Layout... layout) {
    const ResizeCall call{ptr, size, size == 0, core::ReleaseForm::aligned_realloc_call,
                          _ReturnAddress()};
    return checked_resize<crt>(call,
                               [=] { return (real_crt[crt].*original)(ptr, size, layout...); });
}

template <std::size_t crt, auto original, class... Layout>
void* __cdecl hooked_aligned_recalloc(void* ptr, std::size_t count, std::size_t size,
                                      Layout... layout) {
    const ResizeCall call{ptr, count * size, count == 0 || size == 0,
                          core::ReleaseForm::aligned_realloc_call, _ReturnAddress()};
    return checked_resize<crt>(
        call, [=] { return (real_crt[crt].*original)(ptr, count, size, layout...); });
}

template <std::size_t crt, FreeFn CrtFunctions::* original>
void __cdecl hooked_aligned_free(void* ptr) {
    const HookGuard guard;
    if (begin_release(guard, ptr)) {
        release_block(ptr, core::ReleaseForm::aligned_free_call, crt_heap<crt>(), _ReturnAddress());
    } else {
        (real_crt[crt].*original)(ptr);
    }
}

template <std::size_t crt>
void __cdecl hooked_free_dbg(void* ptr, int block_type) {
    const HookGuard guard;
    if (!begin_release(guard, ptr)) {
        real_crt[crt].free_dbg(ptr, block_type);
        return;
    }
    const CrtHeap heap = crt_heap<crt>();
    const ReleaseCheck check =
        check_release(ptr, core::ReleaseForm::free_call, heap, _ReturnAddress());
    if (check.action == ReleaseAction::plain_free) {
        real_crt[crt].free_dbg(check.block, block_type);
    } else if (check.action == ReleaseAction::aligned_free) {
        heap.aligned_free(check.block);
    }
}

// A DLL's CRT calls this on detach; returning means its global destructors have run.
// No guard around the real call: the destructors are user code whose frees must be tracked.
template <std::size_t crt>
int __cdecl hooked_execute_onexit_table(_onexit_table_t* table) {
    on_dll_destructors_starting();
    const int result = real_crt[crt].execute_onexit_table(table);
    finish_pending(table);
    return result;
}

// Called inside a hook (e.g. by a new handler), exit never returns to drop its guard.
// Global destructors run inside exit, so their frees must be tracked.
template <std::size_t crt>
[[noreturn]] void __cdecl hooked_exit(int status) {
    leave_running_hook();
    on_exit_called();
    real_crt[crt].exit(status);
}

// These end the process without the exe's exit report, so mlt.dll prints it when it detaches.
void prepare_end_hook() {
    leave_running_hook();
    prepare_process_end();
}

template <std::size_t crt, ExitFn CrtFunctions::* end_process>
[[noreturn]] void __cdecl hooked_quick_end(int status) {
    prepare_end_hook();
    (real_crt[crt].*end_process)(status);
}

[[noreturn]] void WINAPI hooked_exit_process(UINT status) {
    prepare_end_hook();
    real_exit_process(status);
}

// Pass-through while blocks keep the CRT's own layout.
template <std::size_t crt>
std::size_t __cdecl hooked_msize(void* ptr) {
    const HookGuard guard;
    return real_crt[crt].msize(ptr);
}

template <std::size_t crt>
void __cdecl free_dropping_record(void* ptr) {
    drop_record(ptr);
    real_crt[crt].free(ptr);
}

template <std::size_t crt>
void __cdecl aligned_free_dropping_record(void* ptr) {
    drop_record(ptr);
    real_crt[crt].aligned_free(ptr);
}

template <std::size_t crt>
void __cdecl free_dbg_dropping_record(void* ptr, int block_type) {
    drop_record(ptr);
    real_crt[crt].free_dbg(ptr, block_type);
}

// The size counts only when the call succeeds; frees tells that it releases the block instead.
template <class Resize>
void* resize_moving_record(void* ptr, std::size_t size, bool frees, Resize&& real_resize) {
    if (frees) {
        drop_record(ptr);
        return real_resize();
    }
    const ResizedBlock old_block = begin_resize(ptr);
    void* const moved = real_resize();
    end_resize(old_block, ptr, moved, size);
    return moved;
}

template <std::size_t crt>
void* __cdecl realloc_moving_record(void* ptr, std::size_t size) {
    return resize_moving_record(ptr, size, size == 0,
                                [=] { return real_crt[crt].realloc(ptr, size); });
}

template <std::size_t crt>
void* __cdecl recalloc_moving_record(void* ptr, std::size_t count, std::size_t size) {
    // A product that wraps to zero fails and frees nothing.
    return resize_moving_record(ptr, count * size, count == 0 || size == 0,
                                [=] { return real_crt[crt].recalloc(ptr, count, size); });
}

// Never moves or frees the block, not even for size zero.
template <std::size_t crt>
void* __cdecl expand_resizing_record(void* ptr, std::size_t size) {
    return resize_moving_record(ptr, size, false, [=] { return real_crt[crt].expand(ptr, size); });
}

template <std::size_t crt>
void* __cdecl aligned_realloc_moving_record(void* ptr, std::size_t size, std::size_t alignment) {
    return resize_moving_record(
        ptr, size, size == 0, [=] { return real_crt[crt].aligned_realloc(ptr, size, alignment); });
}

template <std::size_t crt>
void* __cdecl realloc_dbg_moving_record(void* ptr, std::size_t size, int block_type,
                                        const char* file, int line) {
    return resize_moving_record(ptr, size, size == 0, [=] {
        return real_crt[crt].realloc_dbg(ptr, size, block_type, file, line);
    });
}

template <class Function>
Function find_export(HMODULE module, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(module, name));
}

// Only original gives the type, which then picks the debug arguments of a hook template.
template <class Function>
Replacement make_replacement(Function original, std::common_type_t<Function> hook,
                             CrtHook crt_hook) {
    return {reinterpret_cast<void*>(original), reinterpret_cast<void*>(hook),
            crt_hook_kind(crt_hook)};
}

// Skips exports the module lacks, such as _free_dbg in the release CRT.
template <std::size_t count, std::size_t capacity>
void add_replacements(const Replacement (&entries)[count], Replacement (&table)[capacity],
                      std::size_t& table_count) {
    for (const Replacement& entry : entries) {
        if (entry.original != nullptr && table_count < capacity) {
            table[table_count++] = entry;
        }
    }
}

template <std::size_t crt>
void resolve_crt() {
    const HMODULE module = GetModuleHandleW(crt_module_names[crt]);
    if (module == nullptr) {
        return;
    }
    CrtFunctions& real = real_crt[crt];
    real.malloc = find_export<MallocFn>(module, "malloc");
    real.calloc = find_export<CallocFn>(module, "calloc");
    real.realloc = find_export<ReallocFn>(module, "realloc");
    real.free = find_export<FreeFn>(module, "free");
    real.aligned_malloc = find_export<AlignedMallocFn>(module, "_aligned_malloc");
    real.aligned_free = find_export<FreeFn>(module, "_aligned_free");
    real.msize = find_export<MsizeFn>(module, "_msize");
    // Hook all or nothing, so a tracked block is never freed behind our back.
    if (real.malloc == nullptr || real.calloc == nullptr || real.realloc == nullptr ||
        real.free == nullptr || real.aligned_malloc == nullptr || real.aligned_free == nullptr ||
        real.msize == nullptr) {
        return;
    }
    // Debug CRT only; the debug operator delete frees through it.
    real.free_dbg = find_export<FreeDbgFn>(module, "_free_dbg");
    real.is_valid_pointer = find_export<IsValidPointerFn>(module, "_CrtIsValidHeapPointer");
    real.execute_onexit_table = find_export<ExecuteOnexitFn>(module, "_execute_onexit_table");
    real.exit = find_export<ExitFn>(module, "exit");
    real._exit = find_export<ExitFn>(module, "_exit");
    real.c99_exit = find_export<ExitFn>(module, "_Exit");
    real.quick_exit = find_export<ExitFn>(module, "quick_exit");
    real.recalloc = find_export<RecallocFn>(module, "_recalloc");
    real.expand = find_export<ReallocFn>(module, "_expand");
    real.aligned_realloc = find_export<AlignedReallocFn>(module, "_aligned_realloc");
    real.aligned_recalloc = find_export<AlignedRecallocFn>(module, "_aligned_recalloc");
    real.aligned_offset_malloc =
        find_export<AlignedOffsetMallocFn>(module, "_aligned_offset_malloc");
    real.aligned_offset_realloc =
        find_export<AlignedOffsetReallocFn>(module, "_aligned_offset_realloc");
    real.aligned_offset_recalloc =
        find_export<AlignedOffsetRecallocFn>(module, "_aligned_offset_recalloc");
    real.strdup = find_export<DupFn<char>>(module, "_strdup");
    real.wcsdup = find_export<DupFn<wchar_t>>(module, "_wcsdup");
    real.mbsdup = find_export<DupFn<char>>(module, "_mbsdup");
    real.dupenv_s = find_export<DupenvFn<char>>(module, "_dupenv_s");
    real.wdupenv_s = find_export<DupenvFn<wchar_t>>(module, "_wdupenv_s");
    real.malloc_dbg = find_export<MallocDbgFn>(module, "_malloc_dbg");
    real.calloc_dbg = find_export<CallocDbgFn>(module, "_calloc_dbg");
    real.realloc_dbg = find_export<ReallocDbgFn>(module, "_realloc_dbg");
    real.recalloc_dbg = find_export<RecallocDbgFn>(module, "_recalloc_dbg");
    real.expand_dbg = find_export<ReallocDbgFn>(module, "_expand_dbg");
    real.aligned_malloc_dbg = find_export<AlignedMallocDbgFn>(module, "_aligned_malloc_dbg");
    real.aligned_free_dbg = find_export<FreeFn>(module, "_aligned_free_dbg");
    real.aligned_realloc_dbg = find_export<AlignedReallocDbgFn>(module, "_aligned_realloc_dbg");
    real.aligned_recalloc_dbg = find_export<AlignedRecallocDbgFn>(module, "_aligned_recalloc_dbg");
    real.aligned_offset_malloc_dbg =
        find_export<AlignedOffsetMallocDbgFn>(module, "_aligned_offset_malloc_dbg");
    real.aligned_offset_realloc_dbg =
        find_export<AlignedOffsetReallocDbgFn>(module, "_aligned_offset_realloc_dbg");
    real.aligned_offset_recalloc_dbg =
        find_export<AlignedOffsetRecallocDbgFn>(module, "_aligned_offset_recalloc_dbg");
    real.strdup_dbg = find_export<DupDbgFn<char>>(module, "_strdup_dbg");
    real.wcsdup_dbg = find_export<DupDbgFn<wchar_t>>(module, "_wcsdup_dbg");
    real.mbsdup_dbg = find_export<DupDbgFn<char>>(module, "_mbsdup_dbg");
    real.dupenv_s_dbg = find_export<DupenvDbgFn<char>>(module, "_dupenv_s_dbg");
    real.wdupenv_s_dbg = find_export<DupenvDbgFn<wchar_t>>(module, "_wdupenv_s_dbg");
    real.initterm = find_export<InittermFn>(module, "_initterm");
    const Replacement crt_replacements[] = {
        make_replacement(real.malloc, &hooked_malloc<crt>, CrtHook::malloc),
        make_replacement(real.calloc, &hooked_calloc<crt>, CrtHook::calloc),
        make_replacement(real.realloc, &hooked_realloc<crt, &CrtFunctions::realloc>,
                         CrtHook::realloc),
        make_replacement(real.free, &hooked_free<crt>, CrtHook::free),
        make_replacement(real.aligned_malloc, &hooked_aligned_malloc<crt>, CrtHook::aligned_malloc),
        make_replacement(real.aligned_free, &hooked_aligned_free<crt, &CrtFunctions::aligned_free>,
                         CrtHook::aligned_free),
        make_replacement(real.msize, &hooked_msize<crt>, CrtHook::msize),
        make_replacement(real.free_dbg, &hooked_free_dbg<crt>, CrtHook::free_dbg),
        make_replacement(real.execute_onexit_table, &hooked_execute_onexit_table<crt>,
                         CrtHook::execute_onexit_table),
        make_replacement(real.exit, &hooked_exit<crt>, CrtHook::exit),
        make_replacement(real._exit, &hooked_quick_end<crt, &CrtFunctions::_exit>,
                         CrtHook::process_end),
        make_replacement(real.c99_exit, &hooked_quick_end<crt, &CrtFunctions::c99_exit>,
                         CrtHook::process_end),
        make_replacement(real.quick_exit, &hooked_quick_end<crt, &CrtFunctions::quick_exit>,
                         CrtHook::process_end),
        make_replacement(real.recalloc, &hooked_recalloc<crt, &CrtFunctions::recalloc>,
                         CrtHook::realloc),
        make_replacement(real.expand, &hooked_expand<crt, &CrtFunctions::expand>, CrtHook::realloc),
        make_replacement(real.aligned_realloc,
                         &hooked_aligned_realloc<crt, &CrtFunctions::aligned_realloc>,
                         CrtHook::realloc),
        make_replacement(real.aligned_recalloc,
                         &hooked_aligned_recalloc<crt, &CrtFunctions::aligned_recalloc>,
                         CrtHook::realloc),
        make_replacement(real.aligned_offset_malloc,
                         &hooked_aligned_alloc<crt, &CrtFunctions::aligned_offset_malloc>,
                         CrtHook::aligned_malloc),
        make_replacement(real.aligned_offset_realloc,
                         &hooked_aligned_realloc<crt, &CrtFunctions::aligned_offset_realloc>,
                         CrtHook::realloc),
        make_replacement(real.aligned_offset_recalloc,
                         &hooked_aligned_recalloc<crt, &CrtFunctions::aligned_offset_recalloc>,
                         CrtHook::realloc),
        make_replacement(real.strdup, &hooked_dup<crt, &CrtFunctions::strdup>, CrtHook::malloc),
        make_replacement(real.wcsdup, &hooked_dup<crt, &CrtFunctions::wcsdup>, CrtHook::malloc),
        // Often the same function as _strdup, whose hook then serves both names.
        make_replacement(real.mbsdup, &hooked_dup<crt, &CrtFunctions::mbsdup>, CrtHook::malloc),
        make_replacement(real.dupenv_s, &hooked_dupenv<crt, &CrtFunctions::dupenv_s>,
                         CrtHook::malloc),
        make_replacement(real.wdupenv_s, &hooked_dupenv<crt, &CrtFunctions::wdupenv_s>,
                         CrtHook::malloc),
        make_replacement(real.malloc_dbg, &hooked_malloc_dbg<crt>, CrtHook::malloc),
        make_replacement(real.calloc_dbg, &hooked_calloc_dbg<crt>, CrtHook::calloc),
        make_replacement(real.realloc_dbg, &hooked_realloc<crt, &CrtFunctions::realloc_dbg>,
                         CrtHook::realloc),
        make_replacement(real.recalloc_dbg, &hooked_recalloc<crt, &CrtFunctions::recalloc_dbg>,
                         CrtHook::realloc),
        make_replacement(real.expand_dbg, &hooked_expand<crt, &CrtFunctions::expand_dbg>,
                         CrtHook::realloc),
        make_replacement(real.aligned_malloc_dbg,
                         &hooked_aligned_alloc<crt, &CrtFunctions::aligned_malloc_dbg>,
                         CrtHook::aligned_malloc),
        make_replacement(real.aligned_free_dbg,
                         &hooked_aligned_free<crt, &CrtFunctions::aligned_free_dbg>,
                         CrtHook::aligned_free),
        make_replacement(real.aligned_realloc_dbg,
                         &hooked_aligned_realloc<crt, &CrtFunctions::aligned_realloc_dbg>,
                         CrtHook::realloc),
        make_replacement(real.aligned_recalloc_dbg,
                         &hooked_aligned_recalloc<crt, &CrtFunctions::aligned_recalloc_dbg>,
                         CrtHook::realloc),
        make_replacement(real.aligned_offset_malloc_dbg,
                         &hooked_aligned_alloc<crt, &CrtFunctions::aligned_offset_malloc_dbg>,
                         CrtHook::aligned_malloc),
        make_replacement(real.aligned_offset_realloc_dbg,
                         &hooked_aligned_realloc<crt, &CrtFunctions::aligned_offset_realloc_dbg>,
                         CrtHook::realloc),
        make_replacement(real.aligned_offset_recalloc_dbg,
                         &hooked_aligned_recalloc<crt, &CrtFunctions::aligned_offset_recalloc_dbg>,
                         CrtHook::realloc),
        make_replacement(real.strdup_dbg, &hooked_dup<crt, &CrtFunctions::strdup_dbg>,
                         CrtHook::malloc),
        make_replacement(real.wcsdup_dbg, &hooked_dup<crt, &CrtFunctions::wcsdup_dbg>,
                         CrtHook::malloc),
        make_replacement(real.mbsdup_dbg, &hooked_dup<crt, &CrtFunctions::mbsdup_dbg>,
                         CrtHook::malloc),
        make_replacement(real.dupenv_s_dbg, &hooked_dupenv<crt, &CrtFunctions::dupenv_s_dbg>,
                         CrtHook::malloc),
        make_replacement(real.wdupenv_s_dbg, &hooked_dupenv<crt, &CrtFunctions::wdupenv_s_dbg>,
                         CrtHook::malloc),
    };
    static_assert(std::extent_v<decltype(crt_replacements)> == hooks_per_crt);
    add_replacements(crt_replacements, replacements, replacement_count);
    const Replacement crt_record_drops[] = {
        make_replacement(real.realloc, &realloc_moving_record<crt>, CrtHook::realloc),
        make_replacement(real.free, &free_dropping_record<crt>, CrtHook::free),
        make_replacement(real.aligned_free, &aligned_free_dropping_record<crt>,
                         CrtHook::aligned_free),
        make_replacement(real.free_dbg, &free_dbg_dropping_record<crt>, CrtHook::free_dbg),
        make_replacement(real.recalloc, &recalloc_moving_record<crt>, CrtHook::realloc),
        make_replacement(real.expand, &expand_resizing_record<crt>, CrtHook::realloc),
        make_replacement(real.aligned_realloc, &aligned_realloc_moving_record<crt>,
                         CrtHook::realloc),
        make_replacement(real.realloc_dbg, &realloc_dbg_moving_record<crt>, CrtHook::realloc),
    };
    static_assert(std::extent_v<decltype(crt_record_drops)> == record_drops_per_crt);
    add_replacements(crt_record_drops, record_drops, record_drop_count);
}

template <std::size_t... crt>
void resolve_crts(std::index_sequence<crt...>) {
    replacement_count = 0;
    record_drop_count = 0;
    (resolve_crt<crt>(), ...);
    real_exit_process =
        find_export<ExitProcessFn>(GetModuleHandleW(L"kernel32.dll"), "ExitProcess");
    const Replacement end_replacement[] = {
        make_replacement(real_exit_process, &hooked_exit_process, CrtHook::process_end)};
    add_replacements(end_replacement, replacements, replacement_count);
}

void add_heap_replacements() {
    Replacement heap_replacements[max_heap_replacements];
    std::size_t release_count = 0;
    const std::size_t count = resolve_heap_hooks(heap_replacements, release_count, GateMode::hold);
    Replacement passing_replacements[max_heap_replacements];
    resolve_heap_hooks(passing_replacements, release_count, GateMode::pass);
    shared_replacement_count = replacement_count + release_count;
    std::copy_n(replacements, replacement_count, static_crt_replacements);
    for (std::size_t index = 0; index < count; ++index) {
        static_crt_replacements[replacement_count] = passing_replacements[index];
        replacements[replacement_count++] = heap_replacements[index];
    }
    Replacement closing_crt_hooks[max_closing_crt_hooks];
    std::size_t closing_dll_count = 0;
    const std::size_t closing_count =
        resolve_closing_crt_hooks(closing_crt_hooks, closing_dll_count);
    std::copy_n(closing_crt_hooks, closing_count, static_crt_replacements + replacement_count);
    static_crt_replacement_count = replacement_count + closing_dll_count;
    static_crt_exe_replacement_count = replacement_count + closing_count;
    Replacement heap_record_drops[max_heap_record_drops];
    const std::size_t drop_count = resolve_heap_record_drops(heap_record_drops);
    for (std::size_t index = 0; index < drop_count; ++index) {
        record_drops[record_drop_count++] = heap_record_drops[index];
    }
}

bool write_slot(void** slot, void* value, void*) {
    MEMORY_BASIC_INFORMATION page{};
    if (VirtualQuery(slot, &page, sizeof(page)) == 0) {
        return false;
    }
    DWORD old_protect = 0;
    if (!VirtualProtect(slot, sizeof(void*), writable_protection(page.Protect), &old_protect)) {
        return false;
    }
    *slot = value;
    VirtualProtect(slot, sizeof(void*), old_protect, &old_protect);
    return true;
}

// _initterm comes from the CRT's DLL startup, whose detach runs the atexit table.
bool runs_crt_dll_startup(HMODULE module) {
    for (const CrtFunctions& real : real_crt) {
        if (real.initterm != nullptr &&
            module_imports(module, reinterpret_cast<const void*>(real.initterm))) {
            return true;
        }
    }
    return false;
}

// Writes at most utf8_path_capacity bytes, not NUL-terminated; returns their count.
std::size_t copy_module_path(HMODULE module, char* out) {
    wchar_t path[max_path_length];
    DWORD path_length = GetModuleFileNameW(module, path, max_path_length);
    // A truncated path fills the buffer, ending in a null.
    if (path_length >= max_path_length) {
        path_length = max_path_length - 1;
    }
    const int utf8_length =
        path_length == 0
            ? 0
            : WideCharToMultiByte(CP_UTF8, 0, path, static_cast<int>(path_length), out,
                                  static_cast<int>(utf8_path_capacity), nullptr, nullptr);
    return utf8_length > 0 ? static_cast<std::size_t>(utf8_length)
                           : unknown_module.copy(out, unknown_module.size());
}

// Runs under the loader lock, so the line is built on the stack.
void warn_not_hooked(HMODULE module) {
    constexpr std::string_view prefix = "[mlt] could not hook ";
    char line[prefix.size() + utf8_path_capacity + 2];
    std::size_t length = prefix.copy(line, prefix.size());
    length += copy_module_path(module, line + length);
    line[length++] = '\n';
    line[length] = '\0';
    write_stderr({line, length});
    if (runtime_state().options.debugger_output) {
        // No wait here, so a busy listener misses the line.
        DebugOutput(0).send(line);
    }
}

// A shared CRT outside the Windows directory has the same imports, but exports its startup.
bool is_static_crt_module(HMODULE module) {
    return links_static_crt(reinterpret_cast<const unsigned char*>(module)) &&
           find_export<InittermFn>(module, "_initterm") == nullptr;
}

// A CRT takes its own bookkeeping and the blocks of its malloc from HeapAlloc.
// Both would be listed as leaks or listed twice, so such a module only gets the release hooks.
bool is_crt_module(HMODULE module) {
    return find_export<InittermFn>(module, "_initterm") != nullptr;
}

// Returns the patched heap slots only, so banners keep their count.
std::size_t patch_module(HMODULE module, bool is_system, bool has_static_crt,
                         bool& patched_onexit) {
    const SlotWriter writer{&write_slot, nullptr};
    // Windows DLLs keep HeapAlloc blocks for the life of the process, or let ntdll free them.
    const bool hooks_heap_alloc = !is_system && !is_crt_module(module);
    const std::size_t static_crt_count = module == GetModuleHandleW(nullptr)
                                             ? static_crt_exe_replacement_count
                                             : static_crt_replacement_count;
    const std::size_t full_count = has_static_crt ? static_crt_count : replacement_count;
    const PatchResult result = patch_image(reinterpret_cast<unsigned char*>(module),
                                           has_static_crt ? static_crt_replacements : replacements,
                                           hooks_heap_alloc ? full_count : shared_replacement_count,
                                           max_patched_slots - patched_slot_count, writer);
    if (result.status == PatchStatus::over_limit || result.status == PatchStatus::write_failed) {
        warn_not_hooked(module);
        unhooked_dll_seen = true;
    }
    if (result.status != PatchStatus::patched) {
        return 0;
    }
    patched_slot_count += result.slot_count;
    patched_onexit = result.imports_onexit;
    return result.heap_slot_count;
}

// Its callers' hooks saw the block already. Hooking its own HeapFree as well would slow every free
// down, and only help in release builds: the debug CRT frees another address than it handed out.
bool is_hooked_crt(HMODULE module) {
    for (const wchar_t* const name : crt_module_names) {
        if (module == GetModuleHandleW(name)) {
            return true;
        }
    }
    return false;
}

// After the exit handlers, exit ends the process through this import. No heap function is hooked,
// and without the hook the process ends as before.
void patch_end_of_crt(HMODULE module) {
    constexpr const wchar_t* exporters[] = {L"kernel32.dll", L"kernelbase.dll"};
    Replacement ends[std::size(exporters)];
    std::size_t count = 0;
    for (const wchar_t* const exporter : exporters) {
        const auto end_process =
            find_export<ExitProcessFn>(GetModuleHandleW(exporter), "ExitProcess");
        if (end_process != nullptr) {
            ends[count++] =
                make_replacement(end_process, &hooked_exit_process, CrtHook::process_end);
        }
    }
    const SlotWriter writer{&write_slot, nullptr};
    patch_image(reinterpret_cast<unsigned char*>(module), ends, count, SIZE_MAX, writer);
}

// Not limited or counted: such a module adds no records, and mlt keeps nothing per slot.
void patch_record_drops(HMODULE module) {
    if (is_hooked_crt(module)) {
        patch_end_of_crt(module);
        return;
    }
    const SlotWriter writer{&write_slot, nullptr};
    const PatchResult result = patch_image(reinterpret_cast<unsigned char*>(module), record_drops,
                                           record_drop_count, SIZE_MAX, writer);
    if (result.status == PatchStatus::write_failed) {
        warn_not_hooked(module);
        unhooked_dll_seen = true;
    }
}

bool is_system_path(const wchar_t* path, std::size_t path_length) {
    return path_length > windows_dir_length && path[windows_dir_length] == L'\\' &&
           CompareStringOrdinal(path, static_cast<int>(windows_dir_length), windows_dir,
                                static_cast<int>(windows_dir_length), TRUE) == CSTR_EQUAL;
}

bool is_system_module(HMODULE module) {
    wchar_t path[max_path_length];
    const DWORD path_length = GetModuleFileNameW(module, path, max_path_length);
    return path_length < max_path_length && is_system_path(path, path_length);
}

void CALLBACK on_dll_load(ULONG reason, const DllNotificationData* data, void*) {
    if (reason == dll_loaded &&
        !is_system_path(data->full_path->Buffer, data->full_path->Length / sizeof(wchar_t))) {
        unhooked_dll_seen = true;
    }
}

std::size_t patch_loaded_modules(HMODULE self_module, bool hook_system_modules) {
    resolve_crts(std::make_index_sequence<crt_count>{});
    add_heap_replacements();
    windows_dir_length = GetSystemWindowsDirectoryW(windows_dir, MAX_PATH);
    if (windows_dir_length == 0 || windows_dir_length >= MAX_PATH) {
        return 0;
    }
    // Without notifications any DLL could load unseen.
    if (!register_dll_notification(&on_dll_load)) {
        unhooked_dll_seen = true;
    }
    DWORD needed_bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), loaded_modules, sizeof(loaded_modules),
                               &needed_bytes)) {
        return 0;
    }
    const auto listed_count = static_cast<DWORD>(needed_bytes / sizeof(HMODULE));
    const DWORD module_count = listed_count < max_module_count ? listed_count : max_module_count;
    const HMODULE exe_module = GetModuleHandleW(nullptr);
    std::size_t hooked_count = 0;
    for (DWORD index = 0; index < module_count; ++index) {
        const HMODULE module = loaded_modules[index];
        if (module == self_module) {
            continue;
        }
        const bool is_system = is_system_module(module);
        if (!hook_system_modules && is_system) {
            patch_record_drops(module);
            continue;
        }
        bool patched_onexit = false;
        const bool has_static_crt = is_static_crt_module(module);
        const bool is_hooked = patch_module(module, is_system, has_static_crt, patched_onexit) != 0;
        if (is_hooked) {
            ++hooked_count;
        }
        // The exe runs its atexit table inside exit(), not through this import.
        if (patched_onexit && module != exe_module && !is_system && runs_crt_dll_startup(module)) {
            add_pending(module);
        }
        if (!is_system && has_static_crt) {
            add_static_module(module, is_hooked);
        }
    }
    return hooked_count;
}

const void* function_start(const void* address) {
    DWORD64 image_base = 0;
    const RUNTIME_FUNCTION* const function =
        RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(address), &image_base, nullptr);
    return function == nullptr ? nullptr
                               : reinterpret_cast<const void*>(image_base + function->BeginAddress);
}

}  // namespace

std::size_t install_iat_hooks(HMODULE self_module, bool hook_system_modules) {
    AcquireSRWLockExclusive(&patch_lock);
    const std::size_t hooked_count = patch_loaded_modules(self_module, hook_system_modules);
    ReleaseSRWLockExclusive(&patch_lock);
    return hooked_count;
}

std::size_t pending_dll_count() {
    HMODULE listed[max_module_count];
    AcquireSRWLockShared(&pending_lock);
    const std::size_t listed_count = pending_count;
    for (std::size_t index = 0; index < listed_count; ++index) {
        listed[index] = pending_modules[index];
    }
    ReleaseSRWLockShared(&pending_lock);
    // A DLL unloaded without calling the hook must not hold the exit report back.
    std::size_t left_count = listed_count;
    for (std::size_t index = 0; index < listed_count; ++index) {
        if (module_at(listed[index]) != listed[index]) {
            remove_pending(listed[index], left_count);
        }
    }
    return left_count;
}

bool module_imports(HMODULE module, const void* function) {
    return !for_each_import_slot(reinterpret_cast<unsigned char*>(module),
                                 [function](void** slot) { return *slot != function; });
}

bool uses_shared_exit(HMODULE module) {
    AcquireSRWLockShared(&patch_lock);
    bool found = false;
    for (std::size_t index = 0; index < replacement_count && !found; ++index) {
        const Replacement& entry = replacements[index];
        found = entry.kind == HookKind::exit &&
                (module_imports(module, entry.original) || module_imports(module, entry.hook));
    }
    ReleaseSRWLockShared(&patch_lock);
    return found;
}

bool is_running_exit_handlers() {
    void* frames[64];
    DWORD skipped = 0;
    USHORT count = 0;
    do {
        count =
            CaptureStackBackTrace(skipped, static_cast<DWORD>(std::size(frames)), frames, nullptr);
        for (USHORT index = 0; index < count; ++index) {
            const void* const start = function_start(frames[index]);
            for (const CrtFunctions& real : real_crt) {
                if (start != nullptr &&
                    start == reinterpret_cast<const void*>(real.execute_onexit_table)) {
                    return true;
                }
            }
        }
        skipped += count;
    } while (count == std::size(frames));
    return false;
}

bool has_seen_unhooked_dll() { return unhooked_dll_seen; }

}  // namespace mlt::runtime
