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
#include "core/stack_depot.h"
#include "runtime/capture.h"
#include "runtime/debug_output.h"
#include "runtime/dll_notification.h"
#include "runtime/exit_gate.h"
#include "runtime/heap_hooks.h"
#include "runtime/hook_guard.h"
#include "runtime/iat_patch.h"
#include "runtime/modules.h"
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
using GetProcAddressFn = FARPROC(WINAPI*)(HMODULE, LPCSTR);
using ExitProcessFn = void(WINAPI*)(UINT);

struct CrtSource {
    const wchar_t* module_name;
    std::string_view export_prefix;
};

// One hook set per CRT, so every block goes back to the heap it came from.
// Windows DLLs import wrappers with addresses of their own, such as _o_free, which form more sets.
constexpr CrtSource crt_sources[] = {{L"ucrtbase.dll", ""},
                                     {L"ucrtbased.dll", ""},
                                     {L"ucrtbase.dll", "_o_"},
                                     {L"ucrtbased.dll", "_o_"}};
constexpr std::size_t crt_count = std::size(crt_sources);
constexpr std::size_t hooks_per_crt = 46;
constexpr std::size_t max_crt_replacements = crt_count * hooks_per_crt;
// Each exports GetProcAddress and ExitProcess of its own.
constexpr const wchar_t* win32_module_names[] = {L"kernel32.dll", L"kernelbase.dll"};
constexpr std::size_t win32_module_count = std::size(win32_module_names);
// Two GetProcAddress hooks, one per hook set, and one of ExitProcess.
constexpr std::size_t max_win32_replacements = win32_module_count * 3;
constexpr std::size_t max_replacements =
    max_crt_replacements + max_heap_replacements + max_win32_replacements;
constexpr std::size_t record_drops_per_crt = 13;
constexpr std::size_t max_record_drops = crt_count * record_drops_per_crt + max_heap_record_drops;
constexpr DWORD max_path_length = 1024;
// UTF-8 takes at most 3 bytes per UTF-16 unit.
constexpr std::size_t utf8_path_capacity = max_path_length * 3;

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
    // Release CRT only, and only those with a prefix.
    MallocFn malloc_base;
    CallocFn calloc_base;
    ReallocFn realloc_base;
    FreeFn free_base;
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

// Written once per CRT, before its first hook is in a table.
CrtFunctions real_crt[crt_count];
HMODULE crt_modules[crt_count];
GetProcAddressFn real_get_proc_address[win32_module_count];
ExitProcessFn real_exit_process[win32_module_count];
std::atomic<bool> crt_claimed[crt_count];

// Append-only, as a CRT may load late; readers need no lock.
template <std::size_t capacity>
struct GrowingHookTable {
    Replacement entries[capacity];
    std::atomic<std::size_t> count{0};

    HookTable view(bool hooks_heap_alloc = true, bool is_exe = false) const {
        return {entries, count.load(std::memory_order_acquire), hooks_heap_alloc, is_exe};
    }
};

// Taken by the writers of the tables. Its owner calls nothing that may need the loader.
SRWLOCK table_lock = SRWLOCK_INIT;
GrowingHookTable<max_replacements> replacements;
// The same hooks for modules with a static CRT, except that the heap ones never hold a thread.
GrowingHookTable<max_replacements + max_closing_crt_hooks> static_crt_replacements;
// The hooks of Windows DLLs, which only keep the records right.
GrowingHookTable<max_record_drops> record_drops;

// Written once, before any DLL notification.
HMODULE mlt_module = nullptr;
bool hooks_system_modules = false;
wchar_t windows_dir[MAX_PATH];
UINT windows_dir_length = 0;
// Never cleared: such a DLL may have freed tracked blocks before it was unloaded.
std::atomic<bool> unhooked_dll_seen{false};

// The table lives in the image of the DLL whose atexit entries just ran.
void finish_pending(const _onexit_table_t* table) {
    if (finish_pending_dll(table) && pending_dll_count() == 0) {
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
        track_block(old_block.plain_block != nullptr ? old_block.plain_block : call.ptr,
                    old_record.size, old_record.stack_id, old_record.kind, old_record.heap_id);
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
        update_resized(ptr, size, guard.entered() ? capture_stack() : core::invalid_stack_id);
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

template <std::size_t provider>
[[noreturn]] void WINAPI hooked_exit_process(UINT status) {
    prepare_end_hook();
    real_exit_process[provider](status);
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
    void* moved = nullptr;
    __try {
        moved = real_resize();
    } __finally {
        // A new handler may throw through the CRT.
        end_resize(old_block, ptr, moved, size);
    }
    return moved;
}

// Compares addresses, so names, ordinals and forwarded exports are all covered.
template <std::size_t provider, auto& table, bool hooks_heap_alloc>
FARPROC WINAPI hooked_get_proc_address(HMODULE module, LPCSTR name) {
    const FARPROC function = real_get_proc_address[provider](module, name);
    const Replacement* const entry =
        find_original(table.view(hooks_heap_alloc), reinterpret_cast<const void*>(function));
    // Only the CRT itself runs the atexit table and closes its heap, and it does so through its
    // imports.
    // A program may start ExitProcess in another process to end it.
    return entry == nullptr || entry->kind == HookKind::onexit ||
                   entry->kind == HookKind::closing_crt || entry->kind == HookKind::exit_process
               ? function
               : reinterpret_cast<FARPROC>(entry->hook);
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
    void* const resized = real_crt[crt].expand(ptr, size);
    if (resized != nullptr) {
        note_resized_in_place(ptr, size);
    }
    return resized;
}

template <std::size_t crt, auto original, class... Layout>
void* __cdecl aligned_realloc_moving_record(void* ptr, std::size_t size, Layout... layout) {
    return resize_moving_record(ptr, size, size == 0,
                                [=] { return (real_crt[crt].*original)(ptr, size, layout...); });
}

template <std::size_t crt, auto original, class... Layout>
void* __cdecl aligned_recalloc_moving_record(void* ptr, std::size_t count, std::size_t size,
                                             Layout... layout) {
    return resize_moving_record(ptr, count * size, count == 0 || size == 0, [=] {
        return (real_crt[crt].*original)(ptr, count, size, layout...);
    });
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

// The functions of one CRT whose names all start with the same prefix.
struct CrtExports {
    HMODULE handle;
    std::string_view prefix;
};

template <class Function>
Function find_export(const CrtExports& module, std::string_view name) {
    char full_name[64]{};
    const std::size_t prefix_length = module.prefix.copy(full_name, sizeof(full_name) - 1);
    name.copy(full_name + prefix_length, sizeof(full_name) - 1 - prefix_length);
    return find_export<Function>(module.handle, full_name);
}

// Only original gives the type, which then picks the debug arguments of a hook template.
template <class Function>
Replacement make_replacement(Function original, std::common_type_t<Function> hook,
                             CrtHook crt_hook) {
    return {reinterpret_cast<void*>(original), reinterpret_cast<void*>(hook),
            crt_hook_kind(crt_hook)};
}

// Skips exports the module lacks, such as _free_dbg in the release CRT.
template <std::size_t capacity>
void add_replacements(const Replacement* entries, std::size_t count,
                      GrowingHookTable<capacity>& table) {
    AcquireSRWLockExclusive(&table_lock);
    std::size_t table_count = table.count.load(std::memory_order_relaxed);
    for (std::size_t index = 0; index < count && table_count < capacity; ++index) {
        if (entries[index].original != nullptr) {
            table.entries[table_count++] = entries[index];
        }
    }
    table.count.store(table_count, std::memory_order_release);
    ReleaseSRWLockExclusive(&table_lock);
}

// The tables never forget a CRT, so it must stay loaded.
bool pin_module(HMODULE module) {
    HMODULE pinned = nullptr;
    return GetModuleHandleExW(
               GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
               reinterpret_cast<LPCWSTR>(module), &pinned) != FALSE;
}

template <std::size_t crt>
void resolve_crt(HMODULE handle) {
    if (handle == nullptr || crt_claimed[crt].exchange(true) || !pin_module(handle)) {
        return;
    }
    const CrtExports module{handle, crt_sources[crt].export_prefix};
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
    crt_modules[crt] = handle;
    // Debug CRT only; the debug operator delete frees through it.
    real.free_dbg = find_export<FreeDbgFn>(module, "_free_dbg");
    real.is_valid_pointer = find_export<IsValidPointerFn>(handle, "_CrtIsValidHeapPointer");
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
    // Those of the debug CRT return the raw block, without the header of its malloc.
    if (!module.prefix.empty() && real.is_valid_pointer == nullptr) {
        real.malloc_base = find_export<MallocFn>(module, "_malloc_base");
        real.calloc_base = find_export<CallocFn>(module, "_calloc_base");
        real.realloc_base = find_export<ReallocFn>(module, "_realloc_base");
        real.free_base = find_export<FreeFn>(module, "_free_base");
    }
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
        // The release CRT does the same in malloc and _malloc_base, so they share a hook.
        make_replacement(real.malloc_base, &hooked_malloc<crt>, CrtHook::malloc),
        make_replacement(real.calloc_base, &hooked_calloc<crt>, CrtHook::calloc),
        make_replacement(real.realloc_base, &hooked_realloc<crt, &CrtFunctions::realloc_base>,
                         CrtHook::realloc),
        make_replacement(real.free_base, &hooked_free<crt>, CrtHook::free),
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
    add_replacements(crt_replacements, std::size(crt_replacements), replacements);
    add_replacements(crt_replacements, std::size(crt_replacements), static_crt_replacements);
    const Replacement crt_record_drops[] = {
        make_replacement(real.realloc, &realloc_moving_record<crt>, CrtHook::realloc),
        make_replacement(real.free, &free_dropping_record<crt>, CrtHook::free),
        make_replacement(real.aligned_free, &aligned_free_dropping_record<crt>,
                         CrtHook::aligned_free),
        make_replacement(real.free_dbg, &free_dbg_dropping_record<crt>, CrtHook::free_dbg),
        make_replacement(real.recalloc, &recalloc_moving_record<crt>, CrtHook::realloc),
        make_replacement(real.expand, &expand_resizing_record<crt>, CrtHook::realloc),
        make_replacement(real.aligned_realloc,
                         &aligned_realloc_moving_record<crt, &CrtFunctions::aligned_realloc>,
                         CrtHook::realloc),
        make_replacement(real.aligned_recalloc,
                         &aligned_recalloc_moving_record<crt, &CrtFunctions::aligned_recalloc>,
                         CrtHook::realloc),
        make_replacement(real.aligned_offset_realloc,
                         &aligned_realloc_moving_record<crt, &CrtFunctions::aligned_offset_realloc>,
                         CrtHook::realloc),
        make_replacement(
            real.aligned_offset_recalloc,
            &aligned_recalloc_moving_record<crt, &CrtFunctions::aligned_offset_recalloc>,
            CrtHook::realloc),
        make_replacement(real.realloc_base, &realloc_moving_record<crt>, CrtHook::realloc),
        make_replacement(real.free_base, &free_dropping_record<crt>, CrtHook::free),
        make_replacement(real.realloc_dbg, &realloc_dbg_moving_record<crt>, CrtHook::realloc),
    };
    static_assert(std::extent_v<decltype(crt_record_drops)> == record_drops_per_crt);
    add_replacements(crt_record_drops, std::size(crt_record_drops), record_drops);
}

template <std::size_t... crt>
void resolve_loaded_crts(std::index_sequence<crt...>) {
    (resolve_crt<crt>(GetModuleHandleW(crt_sources[crt].module_name)), ...);
}

bool is_same_name(std::wstring_view left, std::wstring_view right) {
    return CompareStringOrdinal(left.data(), static_cast<int>(left.size()), right.data(),
                                static_cast<int>(right.size()), TRUE) == CSTR_EQUAL;
}

template <std::size_t... crt>
void resolve_late_crt(HMODULE module, std::wstring_view name, std::index_sequence<crt...>) {
    (resolve_crt<crt>(is_same_name(name, crt_sources[crt].module_name) ? module : nullptr), ...);
}

void add_heap_replacements() {
    Replacement heap_replacements[max_heap_replacements];
    std::size_t count = resolve_heap_hooks(heap_replacements, GateMode::hold);
    add_replacements(heap_replacements, count, replacements);
    count = resolve_heap_hooks(heap_replacements, GateMode::pass);
    add_replacements(heap_replacements, count, static_crt_replacements);
    Replacement closing_crt_hooks[max_closing_crt_hooks];
    count = resolve_closing_crt_hooks(closing_crt_hooks);
    add_replacements(closing_crt_hooks, count, static_crt_replacements);
    Replacement heap_record_drops[max_heap_record_drops];
    const std::size_t drop_count = resolve_heap_record_drops(heap_record_drops);
    add_replacements(heap_record_drops, drop_count, record_drops);
}

template <std::size_t... provider>
void resolve_win32_functions(std::index_sequence<provider...>) {
    ((real_get_proc_address[provider] = find_export<GetProcAddressFn>(
          GetModuleHandleW(win32_module_names[provider]), "GetProcAddress")),
     ...);
    ((real_exit_process[provider] = find_export<ExitProcessFn>(
          GetModuleHandleW(win32_module_names[provider]), "ExitProcess")),
     ...);
}

template <auto& table, std::size_t... provider>
void add_win32_replacements(std::index_sequence<provider...>) {
    const Replacement entries[] = {
        Replacement{reinterpret_cast<void*>(real_get_proc_address[provider]),
                    reinterpret_cast<void*>(&hooked_get_proc_address<provider, table, true>),
                    HookKind::get_proc_address}...,
        Replacement{reinterpret_cast<void*>(real_get_proc_address[provider]),
                    reinterpret_cast<void*>(&hooked_get_proc_address<provider, table, false>),
                    HookKind::get_proc_address_releases}...,
        Replacement{reinterpret_cast<void*>(real_exit_process[provider]),
                    reinterpret_cast<void*>(&hooked_exit_process<provider>),
                    HookKind::exit_process}...,
    };
    add_replacements(entries, std::size(entries), table);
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

// Returns the UTF-8 form of a module path, kept in the buffer.
std::string_view to_utf8(std::wstring_view path, char (&buffer)[utf8_path_capacity]) {
    const int length =
        path.empty()
            ? 0
            : WideCharToMultiByte(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), buffer,
                                  static_cast<int>(utf8_path_capacity), nullptr, nullptr);
    return length > 0 ? std::string_view(buffer, static_cast<std::size_t>(length))
                      : core::unknown_module;
}

// May run under the loader lock, so the line is built on the stack.
void warn_not_hooked(std::string_view path) {
    constexpr std::string_view prefix = "[mlt] could not hook ";
    char line[prefix.size() + utf8_path_capacity + 2];
    std::size_t length = prefix.copy(line, prefix.size());
    length += path.copy(line + length, utf8_path_capacity);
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
std::size_t patch_module(HMODULE module, std::string_view path, bool is_system, bool has_static_crt,
                         bool& patched_onexit) {
    const SlotWriter writer{&write_slot, nullptr};
    // Windows DLLs keep HeapAlloc blocks for the life of the process, or let ntdll free them.
    const bool hooks_heap_alloc = !is_system && !is_crt_module(module);
    auto* const base = reinterpret_cast<unsigned char*>(module);
    const bool is_exe = module == GetModuleHandleW(nullptr);
    const HookTable table = has_static_crt ? static_crt_replacements.view(hooks_heap_alloc, is_exe)
                                           : replacements.view(hooks_heap_alloc);
    // Such a module may free where mlt does not see it, so its blocks must not be tracked either.
    const bool is_skipped = !is_system && has_unknown_heap_import(base, table);
    const PatchResult result = is_skipped ? PatchResult{PatchStatus::nothing_to_patch, 0, 0, false}
                                          : patch_image(base, table, writer);
    if (is_skipped || result.status == PatchStatus::write_failed) {
        warn_not_hooked(path);
        unhooked_dll_seen = true;
    }
    if (result.status != PatchStatus::patched) {
        return 0;
    }
    patched_onexit = result.imports_onexit;
    return result.heap_slot_count;
}

// Its callers' hooks saw the block already. Hooking its own HeapFree as well would slow every free
// down, and only help in release builds: the debug CRT frees another address than it handed out.
bool is_hooked_crt(HMODULE module) {
    return std::find(std::begin(crt_modules), std::end(crt_modules), module) !=
           std::end(crt_modules);
}

// After the exit handlers, exit ends the process through this import. No heap function is hooked,
// and without the hook the process ends as before.
template <std::size_t... provider>
void patch_end_of_crt(HMODULE module, std::index_sequence<provider...>) {
    const Replacement ends[] = {Replacement{reinterpret_cast<void*>(real_exit_process[provider]),
                                            reinterpret_cast<void*>(&hooked_exit_process<provider>),
                                            HookKind::exit_process}...};
    const SlotWriter writer{&write_slot, nullptr};
    patch_image(reinterpret_cast<unsigned char*>(module),
                HookTable{ends, std::size(ends), false, false}, writer);
}

// Not counted: such a module adds no records.
void patch_record_drops(HMODULE module, std::string_view path) {
    if (is_hooked_crt(module)) {
        patch_end_of_crt(module, std::make_index_sequence<win32_module_count>{});
        return;
    }
    const SlotWriter writer{&write_slot, nullptr};
    const PatchResult result =
        patch_image(reinterpret_cast<unsigned char*>(module), record_drops.view(), writer);
    if (result.status == PatchStatus::write_failed) {
        warn_not_hooked(path);
        unhooked_dll_seen = true;
    }
}

bool is_system_path(std::wstring_view path) {
    return path.size() > windows_dir_length && path[windows_dir_length] == L'\\' &&
           CompareStringOrdinal(path.data(), static_cast<int>(windows_dir_length), windows_dir,
                                static_cast<int>(windows_dir_length), TRUE) == CSTR_EQUAL;
}

// May run twice for a module that loads while mlt starts; the second run only fills gaps.
// All flags of an entry are set again before the DLL runs code; its unload cleared is_pending.
// Readers take no lock, so those known only after the patch come last: is_hooked, is_pending, and
// has_static_crt after both.
void hook_module(HMODULE module, std::wstring_view wide_path, bool is_late) {
    char path_buffer[utf8_path_capacity];
    const std::string_view path = to_utf8(wide_path, path_buffer);
    const bool is_system = is_system_path(wide_path);
    const bool is_exe = module == GetModuleHandleW(nullptr);
    core::ModuleEntry* const entry = add_module(module, path, {is_exe, is_system, is_late});
    if (module == mlt_module) {
        return;
    }
    if (!hooks_system_modules && is_system) {
        patch_record_drops(module, path);
        return;
    }
    // Its allocations stay unseen, but its frees must still drop the records of others.
    if (is_late && entry == nullptr) {
        note_unlisted_dll();
        unhooked_dll_seen = true;
        patch_record_drops(module, path);
        return;
    }
    bool patched_onexit = false;
    const bool has_static_crt = is_static_crt_module(module);
    const bool is_hooked =
        patch_module(module, path, is_system, has_static_crt, patched_onexit) != 0;
    if (is_hooked) {
        note_hooked_module(entry);
    }
    if (entry == nullptr || is_system) {
        return;
    }
    // The exe runs its atexit table inside exit(), not through this import.
    if (patched_onexit && !is_exe && runs_crt_dll_startup(module)) {
        entry->is_pending = true;
    }
    if (has_static_crt) {
        note_static_module(*entry);
    }
}

std::wstring_view to_view(const UNICODE_STRING& text) {
    return {text.Buffer, text.Length / sizeof(wchar_t)};
}

// No code of a loading DLL has run yet. The loader lets no other DLL load or unload meanwhile, and
// ExitProcess waits, so this must never wait for a thread that may do either.
void CALLBACK on_dll_event(ULONG reason, const DllNotificationData* data, void*) {
    if (process_is_exiting()) {
        if (reason == dll_loaded && !is_system_path(to_view(*data->full_path))) {
            unhooked_dll_seen = true;
        }
        return;
    }
    const auto module = static_cast<HMODULE>(data->base);
    if (reason == dll_unloaded) {
        mark_module_unloaded(module);
    } else if (reason == dll_loaded) {
        resolve_late_crt(module, to_view(*data->base_name), std::make_index_sequence<crt_count>{});
        hook_module(module, to_view(*data->full_path), true);
    }
}

void hook_loaded_modules(const LoadedModules& loaded) {
    for (std::size_t index = 0; index < loaded.size(); ++index) {
        wchar_t path[max_path_length];
        // A path that does not fit is cut, and counts as one outside the Windows directory.
        const DWORD length = GetModuleFileNameW(loaded[index], path, max_path_length);
        hook_module(loaded[index], {path, length < max_path_length ? length : length - 1}, false);
    }
}

const void* function_start(const void* address) {
    DWORD64 image_base = 0;
    const RUNTIME_FUNCTION* const function =
        RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(address), &image_base, nullptr);
    return function == nullptr ? nullptr
                               : reinterpret_cast<const void*>(image_base + function->BeginAddress);
}

}  // namespace

void install_iat_hooks(HMODULE self_module, LoadedModules& loaded, bool hook_system_modules) {
    mlt_module = self_module;
    hooks_system_modules = hook_system_modules;
    resolve_loaded_crts(std::make_index_sequence<crt_count>{});
    add_heap_replacements();
    constexpr auto win32_modules = std::make_index_sequence<win32_module_count>{};
    resolve_win32_functions(win32_modules);
    add_win32_replacements<replacements>(win32_modules);
    add_win32_replacements<static_crt_replacements>(win32_modules);
    windows_dir_length = GetSystemWindowsDirectoryW(windows_dir, MAX_PATH);
    if (windows_dir_length == 0 || windows_dir_length >= MAX_PATH) {
        return;
    }
    // Without notifications any DLL could load unseen.
    if (!register_dll_notification(&on_dll_event)) {
        unhooked_dll_seen = true;
    }
    // Listed after that, so no DLL can load in between.
    if (!loaded.read()) {
        unhooked_dll_seen = true;
    }
    hook_loaded_modules(loaded);
}

bool module_imports(HMODULE module, const void* function) {
    return !for_each_import_slot(reinterpret_cast<unsigned char*>(module),
                                 [function](void** slot) { return *slot != function; });
}

bool uses_shared_exit(HMODULE module) {
    const HookTable table = replacements.view();
    bool found = false;
    for (std::size_t index = 0; index < table.count && !found; ++index) {
        const Replacement& entry = table.entries[index];
        found = entry.kind == HookKind::exit &&
                (module_imports(module, entry.original) || module_imports(module, entry.hook));
    }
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
