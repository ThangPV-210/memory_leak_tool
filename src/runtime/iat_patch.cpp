#include "runtime/iat_patch.h"

#include <initializer_list>

namespace mlt::runtime {

namespace {

constexpr DWORD execute_protections =
    PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

struct ReplacementTable {
    const Replacement* entries;
    std::size_t count;
};

// Looks a slot value up by one field: the original export or our hook.
const Replacement* find_replacement(const ReplacementTable& table, void* Replacement::* field,
                                    const void* value) {
    for (std::size_t index = 0; index < table.count; ++index) {
        if (table.entries[index].*field == value) {
            return &table.entries[index];
        }
    }
    return nullptr;
}

bool is_allocate_hook(const Replacement& replacement) {
    return replacement.kind == HookKind::allocate ||
           replacement.kind == HookKind::heap_api_allocate;
}

// Returns false when a write fails.
bool patch_slots(unsigned char* base, const ReplacementTable& table, const SlotWriter& writer,
                 bool allocate_hooks) {
    return for_each_import_slot(base, [&](void** slot) {
        const Replacement* replacement = find_replacement(table, &Replacement::original, *slot);
        if (replacement == nullptr || is_allocate_hook(*replacement) != allocate_hooks) {
            return true;
        }
        return writer.write(slot, replacement->hook, writer.context);
    });
}

// Undoes a partial patch in reverse order: allocate hooks first.
void unpatch_image(unsigned char* base, const ReplacementTable& table, const SlotWriter& writer) {
    for (const bool allocate_hooks : {true, false}) {
        for_each_import_slot(base, [&](void** slot) {
            const Replacement* replacement = find_replacement(table, &Replacement::hook, *slot);
            if (replacement != nullptr && is_allocate_hook(*replacement) == allocate_hooks) {
                writer.write(slot, replacement->original, writer.context);
            }
            return true;
        });
    }
}

}  // namespace

DWORD writable_protection(DWORD protect) {
    return (protect & execute_protections) != 0 ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
}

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

PatchResult patch_image(unsigned char* base, const Replacement* replacements,
                        std::size_t replacement_count, std::size_t slot_budget,
                        const SlotWriter& writer) {
    const ReplacementTable table{replacements, replacement_count};
    PatchResult result{PatchStatus::nothing_to_patch, 0, 0, false};
    for_each_import_slot(base, [&](void** slot) {
        const Replacement* replacement = find_replacement(table, &Replacement::original, *slot);
        if (replacement != nullptr) {
            ++result.slot_count;
            if (replacement->kind == HookKind::onexit) {
                result.imports_onexit = true;
            } else if (replacement->kind != HookKind::exit &&
                       replacement->kind != HookKind::process_end &&
                       replacement->kind != HookKind::heap_api_release) {
                ++result.heap_slot_count;
            }
        }
        return true;
    });
    // All or none: a module with malloc hooked but free not would report false leaks.
    if (result.slot_count == 0) {
        return result;
    }
    if (result.slot_count > slot_budget) {
        result.status = PatchStatus::over_limit;
        return result;
    }
    if (!patch_slots(base, table, writer, false) || !patch_slots(base, table, writer, true)) {
        unpatch_image(base, table, writer);
        result.status = PatchStatus::write_failed;
        return result;
    }
    result.status = PatchStatus::patched;
    return result;
}

}  // namespace mlt::runtime
