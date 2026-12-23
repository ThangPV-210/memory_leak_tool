#pragma once

#include <windows.h>

#include <cstddef>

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
};

struct Replacement {
    void* original;
    void* hook;
    HookKind kind;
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

enum class PatchStatus { nothing_to_patch, over_limit, write_failed, patched };

struct PatchResult {
    PatchStatus status;
    std::size_t slot_count;
    // Onexit, exit and process_end slots are left out, and heap_api_release ones, as they track no
    // block.
    std::size_t heap_slot_count;
    bool imports_onexit;
};

// Keeps execute, since other threads may run code sharing the page.
DWORD writable_protection(DWORD protect);

// Null when the image is not PE64 or imports nothing.
const IMAGE_IMPORT_DESCRIPTOR* find_import_descriptors(const unsigned char* base);

// Stops at the first slot the visitor rejects; returns false then.
template <class Visitor>
bool for_each_import_slot(unsigned char* base, Visitor visit) {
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

// All or none: a failed write puts back every slot of the image that holds a hook.
PatchResult patch_image(unsigned char* base, const Replacement* replacements,
                        std::size_t replacement_count, std::size_t slot_budget,
                        const SlotWriter& writer);

}  // namespace mlt::runtime
