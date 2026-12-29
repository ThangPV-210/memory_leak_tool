#pragma once

#include <windows.h>

#include <cstddef>
#include <cstring>
#include <string_view>

namespace mlt::runtime {

// Allocate hooks are patched after the rest, so a tracked block never leaves through a raw free.
// The heap_api kinds are the Win32 heap functions; the other heap hooks are CRT functions.
enum class HookKind {
    release,
    allocate,
    query,
    onexit,
    exit,
    process_end,
    heap_api_release,
    heap_api_allocate,
    // ExitProcess, whose address must also work in other processes.
    exit_process,
    // GetProcAddress; its two hooks return what the table with or without HeapAlloc hooks holds.
    get_proc_address,
    get_proc_address_releases,
    // What a static CRT calls to drop its heap and locks at exit; the second only in the exe.
    closing_crt,
    closing_exe_crt,
};

struct Replacement {
    void* original;
    void* hook;
    HookKind kind;
};

// What a module gets: the hooks of the entries, with or without those of HeapAlloc.
struct HookTable {
    const Replacement* entries;
    std::size_t count;
    bool hooks_heap_alloc;
    bool is_exe;
};

enum class CrtHook {
    malloc,
    calloc,
    realloc,
    free,
    aligned_malloc,
    aligned_free,
    msize,
    free_dbg,
    execute_onexit_table,
    exit,
    process_end,
};

constexpr HookKind crt_hook_kind(CrtHook hook) {
    switch (hook) {
        case CrtHook::malloc:
        case CrtHook::calloc:
        case CrtHook::aligned_malloc:
            return HookKind::allocate;
        case CrtHook::msize:
            return HookKind::query;
        case CrtHook::execute_onexit_table:
            return HookKind::onexit;
        case CrtHook::exit:
            return HookKind::exit;
        case CrtHook::process_end:
            return HookKind::process_end;
        // Realloc untracks the old block first, so it is patched with the frees.
        case CrtHook::realloc:
        case CrtHook::free:
        case CrtHook::aligned_free:
        case CrtHook::free_dbg:
            break;
    }
    return HookKind::release;
}

// Writes one IAT slot; returns false when the slot cannot be written.
struct SlotWriter {
    bool (*write)(void** slot, void* value, void* context);
    void* context;
};

enum class PatchStatus { nothing_to_patch, write_failed, patched };

struct PatchResult {
    PatchStatus status;
    std::size_t slot_count;
    // Slots that track no block are left out: onexit, exit, process_end, exit_process,
    // heap_api_release and closing ones.
    std::size_t heap_slot_count;
    bool imports_onexit;
};

// Keeps execute, since other threads may run code sharing the page.
DWORD writable_protection(DWORD protect);

// The entry whose original function this is, or null.
const Replacement* find_original(const HookTable& table, const void* function);

// Null when the image is not PE64 or imports nothing.
const IMAGE_IMPORT_DESCRIPTOR* find_import_descriptors(const unsigned char* base);

// Null when the image has no delay-load table, or one with raw addresses, as compilers before 2002
// wrote it. Also null when any part of it lies outside the image: Windows loads such a DLL.
const IMAGE_DELAYLOAD_DESCRIPTOR* find_delay_descriptors(const unsigned char* base);

// Visits delay-load slots too; until the first call they point into the module itself.
// Stops at the first slot the visitor rejects; returns false then.
template <class Visitor>
bool for_each_import_slot(unsigned char* base, Visitor visit) {
    const auto visit_table = [&](DWORD offset) {
        for (auto* slot = reinterpret_cast<void**>(base + offset); *slot != nullptr; ++slot) {
            if (!visit(slot)) {
                return false;
            }
        }
        return true;
    };
    for (auto* descriptor = find_import_descriptors(base);
         descriptor != nullptr && descriptor->Name != 0; ++descriptor) {
        if (!visit_table(descriptor->FirstThunk)) {
            return false;
        }
    }
    for (auto* descriptor = find_delay_descriptors(base);
         descriptor != nullptr && descriptor->DllNameRVA != 0; ++descriptor) {
        if (!visit_table(descriptor->ImportAddressTableRVA)) {
            return false;
        }
    }
    return true;
}

struct NamedImport {
    std::string_view dll;
    std::string_view name;
    const void* const* slot;
};

// Headers of the image, or null when it is not PE64.
const IMAGE_OPTIONAL_HEADER64* find_optional_header(const unsigned char* base);

// Skips ordinals and DLLs without a name table. Returns false when the visitor rejects an import or
// a name lies outside the image; the loader accepts that, so nothing in the table can be trusted.
template <class Visitor>
bool for_each_named_import(const unsigned char* base, Visitor visit) {
    const IMAGE_IMPORT_DESCRIPTOR* descriptor = find_import_descriptors(base);
    if (descriptor == nullptr) {
        return true;
    }
    const IMAGE_OPTIONAL_HEADER64& header = *find_optional_header(base);
    const auto text_at = [&](std::size_t offset) {
        const char* const text = reinterpret_cast<const char*>(base + offset);
        return std::string_view(text, strnlen(text, header.SizeOfImage - offset));
    };
    for (; descriptor->Name != 0; ++descriptor) {
        if (descriptor->OriginalFirstThunk < header.SizeOfHeaders ||
            descriptor->OriginalFirstThunk >= header.SizeOfImage ||
            descriptor->Name >= header.SizeOfImage) {
            continue;
        }
        for (std::size_t index = 0;; ++index) {
            const std::size_t thunk_offset =
                descriptor->OriginalFirstThunk + index * sizeof(IMAGE_THUNK_DATA64);
            if (thunk_offset + sizeof(IMAGE_THUNK_DATA64) > header.SizeOfImage) {
                return false;
            }
            const auto* const thunk =
                reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + thunk_offset);
            if (thunk->u1.AddressOfData == 0) {
                break;
            }
            if (IMAGE_SNAP_BY_ORDINAL64(thunk->u1.Ordinal)) {
                continue;
            }
            const std::size_t name_offset =
                thunk->u1.AddressOfData + offsetof(IMAGE_IMPORT_BY_NAME, Name);
            if (name_offset >= header.SizeOfImage) {
                return false;
            }
            const auto* const slots =
                reinterpret_cast<const void* const*>(base + descriptor->FirstThunk);
            if (!visit(
                    NamedImport{text_at(descriptor->Name), text_at(name_offset), slots + index})) {
                return false;
            }
        }
    }
    return true;
}

// All or none: a failed write puts back every slot of the image that holds a hook.
PatchResult patch_image(unsigned char* base, const HookTable& table, const SlotWriter& writer);

// True when a slot that is named after an allocation or release function mlt hooks holds neither
// the function nor its hook, e.g. because the loader has not filled it in yet.
bool has_unknown_heap_import(const unsigned char* base, const HookTable& table);

}  // namespace mlt::runtime
