#include "runtime/hooks_iat.h"

#include <psapi.h>

#include <corecrt_startup.h>
#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <string_view>
#include <type_traits>
#include <utility>

#include "core/ptr_table.h"
#include "runtime/capture.h"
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

namespace mlt::runtime {

namespace {

using MallocFn = void*(__cdecl*)(std::size_t);
using CallocFn = void*(__cdecl*)(std::size_t, std::size_t);
using ReallocFn = void*(__cdecl*)(void*, std::size_t);
using FreeFn = void(__cdecl*)(void*);
using AlignedMallocFn = void*(__cdecl*)(std::size_t, std::size_t);
using MsizeFn = std::size_t(__cdecl*)(void*);
using FreeDbgFn = void(__cdecl*)(void*, int);
using IsValidPointerFn = int(__cdecl*)(const void*);
using ExecuteOnexitFn = int(__cdecl*)(_onexit_table_t*);
using InittermFn = void(__cdecl*)(_PVFV*, _PVFV*);
using ExitFn = void(__cdecl*)(int);

// One hook set per CRT, so every block goes back to the heap it came from.
constexpr const wchar_t* crt_module_names[] = {L"ucrtbase.dll", L"ucrtbased.dll"};
constexpr std::size_t crt_count = std::size(crt_module_names);
constexpr std::size_t hooks_per_crt = 10;
constexpr std::size_t max_crt_replacements = crt_count * hooks_per_crt;
constexpr std::size_t max_replacements = max_crt_replacements + max_heap_replacements;
constexpr std::size_t record_drops_per_crt = 4;
constexpr std::size_t max_record_drops = crt_count * record_drops_per_crt + max_heap_record_drops;
constexpr DWORD first_module_capacity = 512;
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
    // Never hooked; debug CRT only, checks a pointer without freeing it.
    IsValidPointerFn is_valid_pointer;
    // Never hooked; only tells which modules use the CRT's DLL startup.
    InittermFn initterm;
};

CrtFunctions real_crt[crt_count];

// Everything below is written once, before any DLL notification.
Replacement replacements[max_replacements];
std::size_t replacement_count = 0;
// How many come before the HeapAlloc hooks, which not every module gets.
std::size_t shared_replacement_count = 0;
// The hooks of Windows DLLs, which only keep the records right.
Replacement record_drops[max_record_drops];
std::size_t record_drop_count = 0;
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

void* nested_realloc(ReallocFn real_realloc, void* ptr, std::size_t size) {
    core::AllocRecord record{};
    const bool was_tracked = ptr != nullptr && untrack_block(ptr, &record);
    void* const moved = real_realloc(ptr, size);
    if (moved == nullptr && was_tracked && size != 0) {
        track_block(ptr, record.size, record.stack_id, record.kind, record.heap_id);
    }
    return moved;
}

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

template <std::size_t crt>
void* __cdecl hooked_realloc(void* ptr, std::size_t size) {
    const HookGuard guard;
    if (!guard.entered()) {
        return nested_realloc(real_crt[crt].realloc, ptr, size);
    }
    // Untrack first: once realloc frees the old block, another thread may reuse its address.
    ReleaseCheck old_block{};
    if (ptr != nullptr) {
        old_block =
            check_release(ptr, core::ReleaseForm::realloc_call, crt_heap<crt>(), _ReturnAddress());
    }
    const core::AllocRecord& old_record = old_block.record;
    if (old_block.action != ReleaseAction::plain_free) {
        // The CRT cannot resize this block, so fail and leave it as it was.
        if (old_block.was_tracked) {
            track_block(ptr, old_record.size, old_record.stack_id, old_record.kind);
        }
        return nullptr;
    }
    void* moved = real_crt[crt].realloc(ptr, size);
    if (moved != nullptr) {
        track_block(moved, size, capture_stack());
    } else if (old_block.was_tracked && size != 0) {
        // A failed realloc leaves the old block alive.
        track_block(ptr, old_record.size, old_record.stack_id, old_record.kind, old_record.heap_id);
    }
    return moved;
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

template <std::size_t crt>
void __cdecl hooked_aligned_free(void* ptr) {
    const HookGuard guard;
    if (begin_release(guard, ptr)) {
        release_block(ptr, core::ReleaseForm::aligned_free_call, crt_heap<crt>(), _ReturnAddress());
    } else {
        real_crt[crt].aligned_free(ptr);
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
    if (release_reentry_guard()) {
        leave_hook(current_hook_slot());
    }
    prepare_exit_symbols();
    real_crt[crt].exit(status);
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

template <std::size_t crt>
void* __cdecl realloc_moving_record(void* ptr, std::size_t size) {
    if (size == 0) {
        drop_record(ptr);
        return real_crt[crt].realloc(ptr, size);
    }
    const ResizedBlock old_block = begin_resize(ptr);
    void* const moved = real_crt[crt].realloc(ptr, size);
    end_resize(old_block, ptr, moved, size);
    return moved;
}

template <class Function>
Function find_export(HMODULE module, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(module, name));
}

template <class Function>
Replacement make_replacement(Function original, Function hook, CrtHook crt_hook) {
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
    real.initterm = find_export<InittermFn>(module, "_initterm");
    const Replacement crt_replacements[] = {
        make_replacement(real.malloc, &hooked_malloc<crt>, CrtHook::malloc),
        make_replacement(real.calloc, &hooked_calloc<crt>, CrtHook::calloc),
        make_replacement(real.realloc, &hooked_realloc<crt>, CrtHook::realloc),
        make_replacement(real.free, &hooked_free<crt>, CrtHook::free),
        make_replacement(real.aligned_malloc, &hooked_aligned_malloc<crt>, CrtHook::aligned_malloc),
        make_replacement(real.aligned_free, &hooked_aligned_free<crt>, CrtHook::aligned_free),
        make_replacement(real.msize, &hooked_msize<crt>, CrtHook::msize),
        make_replacement(real.free_dbg, &hooked_free_dbg<crt>, CrtHook::free_dbg),
        make_replacement(real.execute_onexit_table, &hooked_execute_onexit_table<crt>,
                         CrtHook::execute_onexit_table),
        make_replacement(real.exit, &hooked_exit<crt>, CrtHook::exit),
    };
    static_assert(std::extent_v<decltype(crt_replacements)> == hooks_per_crt);
    add_replacements(crt_replacements, replacements, replacement_count);
    const Replacement crt_record_drops[] = {
        make_replacement(real.realloc, &realloc_moving_record<crt>, CrtHook::realloc),
        make_replacement(real.free, &free_dropping_record<crt>, CrtHook::free),
        make_replacement(real.aligned_free, &aligned_free_dropping_record<crt>,
                         CrtHook::aligned_free),
        make_replacement(real.free_dbg, &free_dbg_dropping_record<crt>, CrtHook::free_dbg),
    };
    static_assert(std::extent_v<decltype(crt_record_drops)> == record_drops_per_crt);
    add_replacements(crt_record_drops, record_drops, record_drop_count);
}

template <std::size_t... crt>
void resolve_crts(std::index_sequence<crt...>) {
    replacement_count = 0;
    record_drop_count = 0;
    (resolve_crt<crt>(), ...);
}

void add_heap_replacements() {
    Replacement heap_replacements[max_heap_replacements];
    std::size_t release_count = 0;
    const std::size_t count = resolve_heap_hooks(heap_replacements, release_count);
    shared_replacement_count = replacement_count + release_count;
    for (std::size_t index = 0; index < count; ++index) {
        replacements[replacement_count++] = heap_replacements[index];
    }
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

// Returns the UTF-8 form of a module path, kept in the buffer.
std::string_view to_utf8(std::wstring_view path, char (&buffer)[utf8_path_capacity]) {
    const int length =
        path.empty()
            ? 0
            : WideCharToMultiByte(CP_UTF8, 0, path.data(), static_cast<int>(path.size()), buffer,
                                  static_cast<int>(utf8_path_capacity), nullptr, nullptr);
    return length > 0 ? std::string_view(buffer, static_cast<std::size_t>(length)) : unknown_module;
}

// Runs under the loader lock, so the line is built on the stack.
void warn_not_hooked(std::string_view path) {
    constexpr std::string_view prefix = "[mlt] could not hook ";
    char line[prefix.size() + utf8_path_capacity + 2];
    std::size_t length = prefix.copy(line, prefix.size());
    length += path.copy(line + length, utf8_path_capacity);
    line[length++] = '\n';
    line[length] = '\0';
    write_stderr({line, length});
    if (runtime_state().options.debugger_output) {
        OutputDebugStringA(line);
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

// Returns the patched heap slots; onexit and exit slots are left out, so banners keep their count.
std::size_t patch_module(HMODULE module, std::string_view path, bool is_system,
                         bool& patched_onexit) {
    const SlotWriter writer{&write_slot, nullptr};
    // Windows DLLs keep HeapAlloc blocks for the life of the process, or let ntdll free them.
    // A static CRT gets its blocks from the HeapAlloc of its own module, like a shared one.
    const bool hooks_heap_alloc = !is_system && !is_crt_module(module) &&
                                  !links_static_crt(reinterpret_cast<const unsigned char*>(module));
    const PatchResult result =
        patch_image(reinterpret_cast<unsigned char*>(module), replacements,
                    hooks_heap_alloc ? replacement_count : shared_replacement_count, writer);
    if (result.status == PatchStatus::write_failed) {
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
    for (const wchar_t* const name : crt_module_names) {
        if (module == GetModuleHandleW(name)) {
            return true;
        }
    }
    return false;
}

// Not counted or reported: such a module adds no records.
void patch_record_drops(HMODULE module) {
    if (is_hooked_crt(module)) {
        return;
    }
    const SlotWriter writer{&write_slot, nullptr};
    patch_image(reinterpret_cast<unsigned char*>(module), record_drops, record_drop_count, writer);
}

bool is_system_path(std::wstring_view path) {
    return path.size() > windows_dir_length && path[windows_dir_length] == L'\\' &&
           CompareStringOrdinal(path.data(), static_cast<int>(windows_dir_length), windows_dir,
                                static_cast<int>(windows_dir_length), TRUE) == CSTR_EQUAL;
}

void hook_module(HMODULE module, std::wstring_view wide_path) {
    char path_buffer[utf8_path_capacity];
    const std::string_view path = to_utf8(wide_path, path_buffer);
    core::ModuleEntry* const entry = add_module(module, path);
    const bool is_system = is_system_path(wide_path);
    if (!hooks_system_modules && is_system) {
        patch_record_drops(module);
        return;
    }
    bool patched_onexit = false;
    const bool is_hooked = patch_module(module, path, is_system, patched_onexit) != 0;
    if (is_hooked) {
        note_hooked_module(entry);
    }
    if (entry == nullptr || is_system) {
        return;
    }
    // The exe runs its atexit table inside exit(), not through this import.
    entry->is_pending =
        patched_onexit && module != GetModuleHandleW(nullptr) && runs_crt_dll_startup(module);
    // A hooked heap call proves that the module uses the shared CRT.
    entry->has_static_crt = !is_hooked && is_static_crt_module(module);
}

void CALLBACK on_dll_load(ULONG reason, const DllNotificationData* data, void*) {
    if (reason == dll_loaded &&
        !is_system_path({data->full_path->Buffer, data->full_path->Length / sizeof(wchar_t)})) {
        unhooked_dll_seen = true;
    }
}

// Returns the modules of the process in a buffer the caller frees, or nullptr.
HMODULE* list_loaded_modules(const core::RawAllocator& allocator, DWORD& module_count) {
    DWORD capacity = first_module_capacity;
    for (;;) {
        auto* const modules = static_cast<HMODULE*>(
            allocator.allocate(capacity * sizeof(HMODULE), allocator.context));
        DWORD needed_bytes = 0;
        if (modules == nullptr ||
            !K32EnumProcessModules(GetCurrentProcess(), modules,
                                   static_cast<DWORD>(capacity * sizeof(HMODULE)), &needed_bytes)) {
            if (modules != nullptr) {
                allocator.deallocate(modules, allocator.context);
            }
            return nullptr;
        }
        module_count = static_cast<DWORD>(needed_bytes / sizeof(HMODULE));
        if (module_count <= capacity) {
            return modules;
        }
        allocator.deallocate(modules, allocator.context);
        capacity = module_count * 2;
    }
}

void hook_loaded_modules(HMODULE self_module) {
    const core::RawAllocator allocator = heap_allocator();
    DWORD module_count = 0;
    HMODULE* const modules = list_loaded_modules(allocator, module_count);
    if (modules == nullptr) {
        return;
    }
    for (DWORD index = 0; index < module_count; ++index) {
        if (modules[index] == self_module) {
            continue;
        }
        wchar_t path[max_path_length];
        // A path that does not fit is cut, and counts as one outside the Windows directory.
        const DWORD length = GetModuleFileNameW(modules[index], path, max_path_length);
        hook_module(modules[index], {path, length < max_path_length ? length : length - 1});
    }
    allocator.deallocate(modules, allocator.context);
}

const void* function_start(const void* address) {
    DWORD64 image_base = 0;
    const RUNTIME_FUNCTION* const function =
        RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(address), &image_base, nullptr);
    return function == nullptr ? nullptr
                               : reinterpret_cast<const void*>(image_base + function->BeginAddress);
}

}  // namespace

void install_iat_hooks(HMODULE self_module, bool hook_system_modules) {
    hooks_system_modules = hook_system_modules;
    resolve_crts(std::make_index_sequence<crt_count>{});
    add_heap_replacements();
    windows_dir_length = GetSystemWindowsDirectoryW(windows_dir, MAX_PATH);
    if (windows_dir_length == 0 || windows_dir_length >= MAX_PATH) {
        return;
    }
    // Without notifications any DLL could load unseen.
    if (!register_dll_notification(&on_dll_load)) {
        unhooked_dll_seen = true;
    }
    hook_loaded_modules(self_module);
}

bool module_imports(HMODULE module, const void* function) {
    return !for_each_import_slot(reinterpret_cast<unsigned char*>(module),
                                 [function](void** slot) { return *slot != function; });
}

bool uses_shared_exit(HMODULE module) {
    bool found = false;
    for (std::size_t index = 0; index < replacement_count && !found; ++index) {
        const Replacement& entry = replacements[index];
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

std::size_t static_crt_module_count() { return static_crt_count; }

std::string_view static_crt_module_path(std::size_t index) { return static_crt_paths[index]; }

bool has_seen_unhooked_dll() { return unhooked_dll_seen; }

}  // namespace mlt::runtime
