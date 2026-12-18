#include "runtime/hooks_iat.h"

#include <psapi.h>

#include <cstdint>
#include <iterator>
#include <utility>

#include "core/ptr_table.h"
#include "runtime/capture.h"
#include "runtime/registry.h"

namespace mlt::runtime {

namespace {

using MallocFn = void*(__cdecl*)(std::size_t);
using CallocFn = void*(__cdecl*)(std::size_t, std::size_t);
using ReallocFn = void*(__cdecl*)(void*, std::size_t);
using FreeFn = void(__cdecl*)(void*);
using AlignedMallocFn = void*(__cdecl*)(std::size_t, std::size_t);
using MsizeFn = std::size_t(__cdecl*)(void*);
using FreeDbgFn = void(__cdecl*)(void*, int);

// One hook set per CRT, so every block goes back to the heap it came from.
constexpr const wchar_t* crt_module_names[] = {L"ucrtbase.dll", L"ucrtbased.dll"};
constexpr std::size_t crt_count = std::size(crt_module_names);
constexpr std::size_t hooked_function_count = 8;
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
};

struct Replacement {
    void* original;
    void* hook;
};

CrtFunctions real_crt[crt_count];
Replacement replacements[crt_count][hooked_function_count];
std::size_t patched_slot_count = 0;
HMODULE loaded_modules[max_module_count];

void record_alloc(void* ptr, std::size_t size) {
    if (ptr == nullptr) {
        return;
    }
    ReentryGuard guard;
    if (guard.entered()) {
        track_block(ptr, size, capture_stack());
    }
}

void record_free(void* ptr) {
    if (ptr == nullptr) {
        return;
    }
    ReentryGuard guard;
    if (guard.entered()) {
        untrack_block(ptr);
    }
}

template <std::size_t crt>
void* __cdecl hooked_malloc(std::size_t size) {
    void* ptr = real_crt[crt].malloc(size);
    record_alloc(ptr, size);
    return ptr;
}

template <std::size_t crt>
void* __cdecl hooked_calloc(std::size_t count, std::size_t size) {
    void* ptr = real_crt[crt].calloc(count, size);
    // A successful calloc means count * size did not overflow.
    record_alloc(ptr, count * size);
    return ptr;
}

template <std::size_t crt>
void* __cdecl hooked_realloc(void* ptr, std::size_t size) {
    ReentryGuard guard;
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
    record_free(ptr);
    real_crt[crt].free(ptr);
}

template <std::size_t crt>
void* __cdecl hooked_aligned_malloc(std::size_t size, std::size_t alignment) {
    void* ptr = real_crt[crt].aligned_malloc(size, alignment);
    record_alloc(ptr, size);
    return ptr;
}

template <std::size_t crt>
void __cdecl hooked_aligned_free(void* ptr) {
    record_free(ptr);
    real_crt[crt].aligned_free(ptr);
}

template <std::size_t crt>
void __cdecl hooked_free_dbg(void* ptr, int block_type) {
    record_free(ptr);
    real_crt[crt].free_dbg(ptr, block_type);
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
Replacement make_replacement(Function original, Function hook) {
    return {reinterpret_cast<void*>(original), reinterpret_cast<void*>(hook)};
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
    Replacement* const replacement = replacements[crt];
    replacement[0] = make_replacement(real.malloc, &hooked_malloc<crt>);
    replacement[1] = make_replacement(real.calloc, &hooked_calloc<crt>);
    replacement[2] = make_replacement(real.realloc, &hooked_realloc<crt>);
    replacement[3] = make_replacement(real.free, &hooked_free<crt>);
    replacement[4] = make_replacement(real.aligned_malloc, &hooked_aligned_malloc<crt>);
    replacement[5] = make_replacement(real.aligned_free, &hooked_aligned_free<crt>);
    replacement[6] = make_replacement(real.msize, &hooked_msize<crt>);
    replacement[7] = make_replacement(real.free_dbg, &hooked_free_dbg<crt>);
}

template <std::size_t... crt>
void resolve_crts(std::index_sequence<crt...>) {
    (resolve_crt<crt>(), ...);
}

void* find_hook(void* current) {
    for (const auto& crt_replacements : replacements) {
        for (const Replacement& replacement : crt_replacements) {
            if (replacement.original != nullptr && replacement.original == current) {
                return replacement.hook;
            }
        }
    }
    return nullptr;
}

bool write_slot(void** slot, void* value) {
    DWORD old_protect = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_protect)) {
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

std::size_t patch_module(HMODULE module) {
    auto* const base = reinterpret_cast<unsigned char*>(module);
    std::size_t patched_count = 0;
    for (auto* descriptor = find_import_descriptors(base);
         descriptor != nullptr && descriptor->Name != 0; ++descriptor) {
        for (auto* slot = reinterpret_cast<void**>(base + descriptor->FirstThunk); *slot != nullptr;
             ++slot) {
            void* const hook = find_hook(*slot);
            if (hook == nullptr || patched_slot_count == max_patched_slots) {
                continue;
            }
            if (write_slot(slot, hook)) {
                ++patched_slot_count;
                ++patched_count;
            }
        }
    }
    return patched_count;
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

}  // namespace

std::size_t install_iat_hooks(HMODULE self_module, bool hook_system_modules) {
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
    std::size_t hooked_count = 0;
    for (DWORD index = 0; index < module_count; ++index) {
        const HMODULE module = loaded_modules[index];
        if (module == self_module ||
            (!hook_system_modules && is_system_module(module, windows_dir, windows_dir_length))) {
            continue;
        }
        if (patch_module(module) != 0) {
            ++hooked_count;
        }
    }
    return hooked_count;
}

bool module_imports(HMODULE module, const void* function) {
    const auto* const base = reinterpret_cast<const unsigned char*>(module);
    for (auto* descriptor = find_import_descriptors(base);
         descriptor != nullptr && descriptor->Name != 0; ++descriptor) {
        for (auto* slot = reinterpret_cast<void* const*>(base + descriptor->FirstThunk);
             *slot != nullptr; ++slot) {
            if (*slot == function) {
                return true;
            }
        }
    }
    return false;
}

}  // namespace mlt::runtime
