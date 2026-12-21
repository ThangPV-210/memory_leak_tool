#include "runtime/hooks_iat.h"

#include <psapi.h>

#include <corecrt_startup.h>

#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <string_view>
#include <type_traits>
#include <utility>

#include "core/ptr_table.h"
#include "runtime/capture.h"
#include "runtime/registry.h"
#include "runtime/report.h"

namespace mlt::runtime {

namespace {

using MallocFn = void*(__cdecl*)(std::size_t);
using CallocFn = void*(__cdecl*)(std::size_t, std::size_t);
using ReallocFn = void*(__cdecl*)(void*, std::size_t);
using FreeFn = void(__cdecl*)(void*);
using AlignedMallocFn = void*(__cdecl*)(std::size_t, std::size_t);
using MsizeFn = std::size_t(__cdecl*)(void*);
using FreeDbgFn = void(__cdecl*)(void*, int);
using ExecuteOnexitFn = int(__cdecl*)(_onexit_table_t*);
using InittermFn = void(__cdecl*)(_PVFV*, _PVFV*);
using ExitFn = void(__cdecl*)(int);

// One hook set per CRT, so every block goes back to the heap it came from.
constexpr const wchar_t* crt_module_names[] = {L"ucrtbase.dll", L"ucrtbased.dll"};
constexpr std::size_t crt_count = std::size(crt_module_names);
constexpr std::size_t hooks_per_crt = 10;
constexpr std::size_t max_replacements = crt_count * hooks_per_crt;
constexpr std::size_t max_patched_slots = 1024;
constexpr DWORD max_module_count = 1024;
constexpr DWORD max_path_length = 1024;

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
    // Never hooked; only tells which modules use the CRT's DLL startup.
    InittermFn initterm;
};

// Allocate hooks are patched after the rest, so a tracked block never leaves through a raw free.
enum class HookKind { release, allocate, query, onexit, exit };

struct Replacement {
    void* original;
    void* hook;
    HookKind kind;
};

CrtFunctions real_crt[crt_count];

// Everything below is only touched under patch_lock.
SRWLOCK patch_lock = SRWLOCK_INIT;
Replacement replacements[max_replacements];
std::size_t replacement_count = 0;
std::size_t patched_slot_count = 0;
HMODULE loaded_modules[max_module_count];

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
void record_alloc(const ReentryGuard& guard, void* ptr, std::size_t size) {
    if (guard.entered() && ptr != nullptr) {
        track_block(ptr, size, capture_stack());
    }
}

void record_free(const ReentryGuard& guard, void* ptr) {
    if (guard.entered() && ptr != nullptr) {
        untrack_block(ptr);
    }
}

template <std::size_t crt>
void* __cdecl hooked_malloc(std::size_t size) {
    const ReentryGuard guard;
    void* ptr = real_crt[crt].malloc(size);
    record_alloc(guard, ptr, size);
    return ptr;
}

template <std::size_t crt>
void* __cdecl hooked_calloc(std::size_t count, std::size_t size) {
    const ReentryGuard guard;
    void* ptr = real_crt[crt].calloc(count, size);
    // A successful calloc means count * size did not overflow.
    record_alloc(guard, ptr, count * size);
    return ptr;
}

template <std::size_t crt>
void* __cdecl hooked_realloc(void* ptr, std::size_t size) {
    const ReentryGuard guard;
    if (!guard.entered()) {
        return real_crt[crt].realloc(ptr, size);
    }
    core::AllocRecord old_record{};
    // Untrack first: once realloc frees the old block, another thread may reuse its address.
    const bool was_tracked = ptr != nullptr && untrack_block(ptr, &old_record);
    void* moved = real_crt[crt].realloc(ptr, size);
    if (moved != nullptr) {
        track_block(moved, size, capture_stack());
    } else if (was_tracked && size != 0) {
        // A failed realloc leaves the old block alive.
        track_block(ptr, old_record.size, old_record.stack_id);
    }
    return moved;
}

template <std::size_t crt>
void __cdecl hooked_free(void* ptr) {
    const ReentryGuard guard;
    record_free(guard, ptr);
    real_crt[crt].free(ptr);
}

template <std::size_t crt>
void* __cdecl hooked_aligned_malloc(std::size_t size, std::size_t alignment) {
    const ReentryGuard guard;
    void* ptr = real_crt[crt].aligned_malloc(size, alignment);
    record_alloc(guard, ptr, size);
    return ptr;
}

template <std::size_t crt>
void __cdecl hooked_aligned_free(void* ptr) {
    const ReentryGuard guard;
    record_free(guard, ptr);
    real_crt[crt].aligned_free(ptr);
}

template <std::size_t crt>
void __cdecl hooked_free_dbg(void* ptr, int block_type) {
    const ReentryGuard guard;
    record_free(guard, ptr);
    real_crt[crt].free_dbg(ptr, block_type);
}

// A DLL's CRT calls this on detach; returning means its global destructors have run.
// No guard around the real call: the destructors are user code whose frees must be tracked.
template <std::size_t crt>
int __cdecl hooked_execute_onexit_table(_onexit_table_t* table) {
    const int result = real_crt[crt].execute_onexit_table(table);
    finish_pending(table);
    return result;
}

// Called inside a hook (e.g. by a new handler), exit never returns to drop its guard.
// Global destructors run inside exit, so their frees must be tracked.
template <std::size_t crt>
[[noreturn]] void __cdecl hooked_exit(int status) {
    release_reentry_guard();
    real_crt[crt].exit(status);
}

// Pass-through while blocks keep the CRT's own layout.
template <std::size_t crt>
std::size_t __cdecl hooked_msize(void* ptr) {
    return real_crt[crt].msize(ptr);
}

template <class Function>
Function find_export(HMODULE module, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(module, name));
}

template <class Function>
Replacement make_replacement(Function original, Function hook, HookKind kind) {
    return {reinterpret_cast<void*>(original), reinterpret_cast<void*>(hook), kind};
}

// Skips exports the module lacks, such as _free_dbg in the release CRT.
template <std::size_t count>
void add_replacements(const Replacement (&entries)[count]) {
    for (const Replacement& entry : entries) {
        if (entry.original != nullptr && replacement_count < max_replacements) {
            replacements[replacement_count++] = entry;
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
    real.execute_onexit_table = find_export<ExecuteOnexitFn>(module, "_execute_onexit_table");
    real.exit = find_export<ExitFn>(module, "exit");
    real.initterm = find_export<InittermFn>(module, "_initterm");
    // Realloc untracks the old block first, so it is patched with the frees.
    const Replacement crt_replacements[] = {
        make_replacement(real.malloc, &hooked_malloc<crt>, HookKind::allocate),
        make_replacement(real.calloc, &hooked_calloc<crt>, HookKind::allocate),
        make_replacement(real.realloc, &hooked_realloc<crt>, HookKind::release),
        make_replacement(real.free, &hooked_free<crt>, HookKind::release),
        make_replacement(real.aligned_malloc, &hooked_aligned_malloc<crt>, HookKind::allocate),
        make_replacement(real.aligned_free, &hooked_aligned_free<crt>, HookKind::release),
        make_replacement(real.msize, &hooked_msize<crt>, HookKind::query),
        make_replacement(real.free_dbg, &hooked_free_dbg<crt>, HookKind::release),
        make_replacement(real.execute_onexit_table, &hooked_execute_onexit_table<crt>,
                         HookKind::onexit),
        make_replacement(real.exit, &hooked_exit<crt>, HookKind::exit),
    };
    static_assert(std::extent_v<decltype(crt_replacements)> == hooks_per_crt);
    add_replacements(crt_replacements);
}

template <std::size_t... crt>
void resolve_crts(std::index_sequence<crt...>) {
    replacement_count = 0;
    (resolve_crt<crt>(), ...);
}

// Looks a slot value up by one field: the original export or our hook.
const Replacement* find_replacement(void* Replacement::* field, const void* value) {
    for (std::size_t index = 0; index < replacement_count; ++index) {
        if (replacements[index].*field == value) {
            return &replacements[index];
        }
    }
    return nullptr;
}

constexpr DWORD execute_protections =
    PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

bool write_slot(void** slot, void* value) {
    MEMORY_BASIC_INFORMATION page{};
    if (VirtualQuery(slot, &page, sizeof(page)) == 0) {
        return false;
    }
    // Keep execute, since other threads may run code sharing the page.
    const DWORD writable_protect =
        (page.Protect & execute_protections) != 0 ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
    DWORD old_protect = 0;
    if (!VirtualProtect(slot, sizeof(void*), writable_protect, &old_protect)) {
        return false;
    }
    *slot = value;
    VirtualProtect(slot, sizeof(void*), old_protect, &old_protect);
    return true;
}

// Null when the module is not PE64 or imports nothing.
const IMAGE_IMPORT_DESCRIPTOR* find_import_descriptors(const unsigned char* base) {
    const auto* dos_header = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos_header->e_magic != IMAGE_DOS_SIGNATURE) {
        return nullptr;
    }
    const auto* nt_headers =
        reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos_header->e_lfanew);
    if (nt_headers->Signature != IMAGE_NT_SIGNATURE ||
        nt_headers->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return nullptr;
    }
    const IMAGE_DATA_DIRECTORY& imports =
        nt_headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (imports.VirtualAddress == 0) {
        return nullptr;
    }
    return reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
}

// Stops at the first slot the visitor rejects; returns false then.
template <class Visitor>
bool for_each_import_slot(HMODULE module, Visitor visit) {
    auto* const base = reinterpret_cast<unsigned char*>(module);
    for (auto* descriptor = find_import_descriptors(base);
         descriptor != nullptr && descriptor->Name != 0; ++descriptor) {
        for (auto* slot = reinterpret_cast<void**>(base + descriptor->FirstThunk); *slot != nullptr;
             ++slot) {
            if (!visit(slot)) {
                return false;
            }
        }
    }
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

bool is_allocate_hook(const Replacement& replacement) {
    return replacement.kind == HookKind::allocate;
}

// Returns false when a write fails.
bool patch_slots(HMODULE module, bool allocate_hooks) {
    return for_each_import_slot(module, [allocate_hooks](void** slot) {
        const Replacement* replacement = find_replacement(&Replacement::original, *slot);
        if (replacement == nullptr || is_allocate_hook(*replacement) != allocate_hooks) {
            return true;
        }
        return write_slot(slot, replacement->hook);
    });
}

// Undoes a partial patch in reverse order: allocate hooks first.
void unpatch_module(HMODULE module) {
    for (const bool allocate_hooks : {true, false}) {
        for_each_import_slot(module, [allocate_hooks](void** slot) {
            const Replacement* replacement = find_replacement(&Replacement::hook, *slot);
            if (replacement != nullptr && is_allocate_hook(*replacement) == allocate_hooks) {
                write_slot(slot, replacement->original);
            }
            return true;
        });
    }
}

// Runs under the loader lock, so the line is built on the stack.
void warn_not_hooked(HMODULE module) {
    constexpr std::string_view prefix = "[mlt] could not hook ";
    constexpr std::string_view unknown_module = "<unknown module>";
    // UTF-8 takes at most 3 bytes per UTF-16 unit.
    constexpr std::size_t utf8_capacity = max_path_length * 3;
    wchar_t path[max_path_length];
    DWORD path_length = GetModuleFileNameW(module, path, max_path_length);
    // A truncated path fills the buffer, ending in a null.
    if (path_length >= max_path_length) {
        path_length = max_path_length - 1;
    }
    char line[prefix.size() + utf8_capacity + 1];
    std::size_t length = prefix.copy(line, prefix.size());
    const int utf8_length =
        path_length == 0
            ? 0
            : WideCharToMultiByte(CP_UTF8, 0, path, static_cast<int>(path_length), line + length,
                                  static_cast<int>(utf8_capacity), nullptr, nullptr);
    if (utf8_length > 0) {
        length += static_cast<std::size_t>(utf8_length);
    } else {
        length += unknown_module.copy(line + length, unknown_module.size());
    }
    line[length++] = '\n';
    write_stderr({line, length});
}

// Returns the patched heap slots; onexit and exit slots are left out, so banners keep their count.
std::size_t patch_module(HMODULE module, bool& patched_onexit) {
    std::size_t slot_count = 0;
    std::size_t heap_slot_count = 0;
    bool imports_onexit = false;
    for_each_import_slot(module, [&](void** slot) {
        const Replacement* replacement = find_replacement(&Replacement::original, *slot);
        if (replacement != nullptr) {
            ++slot_count;
            if (replacement->kind == HookKind::onexit) {
                imports_onexit = true;
            } else if (replacement->kind != HookKind::exit) {
                ++heap_slot_count;
            }
        }
        return true;
    });
    // All or none: a module with malloc hooked but free not would report false leaks.
    if (slot_count == 0) {
        return 0;
    }
    if (slot_count > max_patched_slots - patched_slot_count) {
        warn_not_hooked(module);
        return 0;
    }
    if (!patch_slots(module, false) || !patch_slots(module, true)) {
        unpatch_module(module);
        warn_not_hooked(module);
        return 0;
    }
    patched_slot_count += slot_count;
    patched_onexit = imports_onexit;
    return heap_slot_count;
}

bool is_system_module(HMODULE module, const wchar_t* windows_dir, UINT windows_dir_length) {
    wchar_t path[max_path_length];
    const DWORD path_length = GetModuleFileNameW(module, path, max_path_length);
    if (path_length <= windows_dir_length || path_length >= max_path_length) {
        return false;
    }
    return path[windows_dir_length] == L'\\' &&
           CompareStringOrdinal(path, static_cast<int>(windows_dir_length), windows_dir,
                                static_cast<int>(windows_dir_length), TRUE) == CSTR_EQUAL;
}

std::size_t patch_loaded_modules(HMODULE self_module, bool hook_system_modules) {
    resolve_crts(std::make_index_sequence<crt_count>{});
    wchar_t windows_dir[MAX_PATH];
    const UINT windows_dir_length = GetSystemWindowsDirectoryW(windows_dir, MAX_PATH);
    if (windows_dir_length == 0 || windows_dir_length >= MAX_PATH) {
        return 0;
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
        const bool is_system = is_system_module(module, windows_dir, windows_dir_length);
        if (!hook_system_modules && is_system) {
            continue;
        }
        bool patched_onexit = false;
        if (patch_module(module, patched_onexit) != 0) {
            ++hooked_count;
        }
        // The exe runs its atexit table inside exit(), not through this import.
        if (patched_onexit && module != exe_module && !is_system && runs_crt_dll_startup(module)) {
            add_pending(module);
        }
    }
    return hooked_count;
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
    return !for_each_import_slot(module, [function](void** slot) { return *slot != function; });
}

}  // namespace mlt::runtime
