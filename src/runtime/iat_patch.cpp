#include "runtime/iat_patch.h"

#include <algorithm>
#include <initializer_list>
#include <iterator>

namespace mlt::runtime {

namespace {

constexpr DWORD execute_protections =
    PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;

constexpr std::string_view crt_dll_prefixes[] = {"ucrtbase", "api-ms-win-crt-"};
constexpr std::string_view crt_heap_functions[] = {"malloc",
                                                   "calloc",
                                                   "realloc",
                                                   "free",
                                                   "_recalloc",
                                                   "_expand",
                                                   "_strdup",
                                                   "_wcsdup",
                                                   "_mbsdup",
                                                   "_dupenv_s",
                                                   "_wdupenv_s",
                                                   "_aligned_malloc",
                                                   "_aligned_free",
                                                   "_aligned_realloc",
                                                   "_aligned_recalloc",
                                                   "_aligned_offset_malloc",
                                                   "_aligned_offset_realloc",
                                                   "_aligned_offset_recalloc",
                                                   "_malloc_dbg",
                                                   "_calloc_dbg",
                                                   "_realloc_dbg",
                                                   "_free_dbg",
                                                   "_recalloc_dbg",
                                                   "_expand_dbg",
                                                   "_strdup_dbg",
                                                   "_wcsdup_dbg",
                                                   "_mbsdup_dbg",
                                                   "_dupenv_s_dbg",
                                                   "_wdupenv_s_dbg",
                                                   "_aligned_malloc_dbg",
                                                   "_aligned_free_dbg",
                                                   "_aligned_realloc_dbg",
                                                   "_aligned_recalloc_dbg",
                                                   "_aligned_offset_malloc_dbg",
                                                   "_aligned_offset_realloc_dbg",
                                                   "_aligned_offset_recalloc_dbg"};
constexpr std::string_view windows_dll_prefixes[] = {"kernel32.", "kernelbase.", "ntdll.",
                                                     "api-ms-win-core-heap-"};
constexpr std::string_view windows_heap_functions[] = {
    "HeapAlloc",       "HeapReAlloc",       "HeapFree",    "HeapDestroy",
    "RtlAllocateHeap", "RtlReAllocateHeap", "RtlFreeHeap", "RtlDestroyHeap"};

bool belongs_to(const HookTable& table, HookKind kind) {
    if (kind == HookKind::get_proc_address_releases) {
        return !table.hooks_heap_alloc;
    }
    if (kind == HookKind::closing_exe_crt && !table.is_exe) {
        return false;
    }
    return table.hooks_heap_alloc ||
           (kind != HookKind::heap_api_allocate && kind != HookKind::get_proc_address &&
            kind != HookKind::closing_crt && kind != HookKind::closing_exe_crt);
}

bool is_heap_hook(HookKind kind) {
    return kind == HookKind::release || kind == HookKind::allocate || kind == HookKind::query ||
           kind == HookKind::heap_api_allocate;
}

// Whether a table of entries that ends with an empty one lies inside the image.
template <class Entry, class IsEnd>
bool is_table_in_image(const unsigned char* base, std::size_t offset, std::size_t image_size,
                       IsEnd is_end) {
    for (; offset + sizeof(Entry) <= image_size; offset += sizeof(Entry)) {
        if (is_end(*reinterpret_cast<const Entry*>(base + offset))) {
            return true;
        }
    }
    return false;
}

// Looks a slot value up by one field: the original export or our hook.
const Replacement* find_replacement(const HookTable& table, void* Replacement::* field,
                                    const void* value) {
    for (std::size_t index = 0; index < table.count; ++index) {
        const Replacement& entry = table.entries[index];
        if (entry.*field == value && belongs_to(table, entry.kind)) {
            return &entry;
        }
    }
    return nullptr;
}

bool is_allocate_hook(const Replacement& replacement) {
    return replacement.kind == HookKind::allocate ||
           replacement.kind == HookKind::heap_api_allocate;
}

// Returns false when a write fails.
bool patch_slots(unsigned char* base, const HookTable& table, const SlotWriter& writer,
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
void unpatch_image(unsigned char* base, const HookTable& table, const SlotWriter& writer) {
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

bool starts_with_any(std::string_view dll, const std::string_view* prefixes, std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        const std::string_view prefix = prefixes[index];
        if (dll.size() >= prefix.size() &&
            _strnicmp(dll.data(), prefix.data(), prefix.size()) == 0) {
            return true;
        }
    }
    return false;
}

bool contains(const std::string_view* names, std::size_t count, std::string_view name) {
    return std::find(names, names + count, name) != names + count;
}

// ucrtbase.dll also exports each function as a wrapper with this prefix, such as _o_free.
std::string_view without_wrapper_prefix(std::string_view name) {
    constexpr std::string_view prefix = "_o_";
    return name.substr(0, prefix.size()) == prefix ? name.substr(prefix.size()) : name;
}

bool is_heap_import(const NamedImport& import) {
    return (contains(crt_heap_functions, std::size(crt_heap_functions),
                     without_wrapper_prefix(import.name)) &&
            starts_with_any(import.dll, crt_dll_prefixes, std::size(crt_dll_prefixes))) ||
           (contains(windows_heap_functions, std::size(windows_heap_functions), import.name) &&
            starts_with_any(import.dll, windows_dll_prefixes, std::size(windows_dll_prefixes)));
}

}  // namespace

DWORD writable_protection(DWORD protect) {
    return (protect & execute_protections) != 0 ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
}

const IMAGE_OPTIONAL_HEADER64* find_optional_header(const unsigned char* base) {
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
    return &nt_headers->OptionalHeader;
}

const IMAGE_IMPORT_DESCRIPTOR* find_import_descriptors(const unsigned char* base) {
    const IMAGE_OPTIONAL_HEADER64* const header = find_optional_header(base);
    if (header == nullptr ||
        header->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress == 0) {
        return nullptr;
    }
    return reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(
        base + header->DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
}

const IMAGE_DELAYLOAD_DESCRIPTOR* find_delay_descriptors(const unsigned char* base) {
    const IMAGE_OPTIONAL_HEADER64* const header = find_optional_header(base);
    if (header == nullptr) {
        return nullptr;
    }
    const IMAGE_DATA_DIRECTORY& delay_imports =
        header->DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT];
    if (delay_imports.VirtualAddress == 0) {
        return nullptr;
    }
    const std::size_t image_size = header->SizeOfImage;
    bool is_valid = true;
    const auto is_end = [&](const IMAGE_DELAYLOAD_DESCRIPTOR& descriptor) {
        if (descriptor.DllNameRVA == 0) {
            return true;
        }
        is_valid = descriptor.Attributes.RvaBased != 0 && descriptor.DllNameRVA < image_size &&
                   is_table_in_image<void*>(
                       base, descriptor.ImportAddressTableRVA, image_size,
                       [](const void* slot) { return slot == nullptr; });
        return !is_valid;
    };
    if (!is_table_in_image<IMAGE_DELAYLOAD_DESCRIPTOR>(base, delay_imports.VirtualAddress,
                                                       image_size, is_end) ||
        !is_valid) {
        return nullptr;
    }
    return reinterpret_cast<const IMAGE_DELAYLOAD_DESCRIPTOR*>(base + delay_imports.VirtualAddress);
}

const Replacement* find_original(const HookTable& table, const void* function) {
    return find_replacement(table, &Replacement::original, function);
}

PatchResult patch_image(unsigned char* base, const HookTable& table, const SlotWriter& writer) {
    PatchResult result{PatchStatus::nothing_to_patch, 0, 0, false};
    for_each_import_slot(base, [&](void** slot) {
        const Replacement* replacement = find_replacement(table, &Replacement::original, *slot);
        if (replacement != nullptr) {
            ++result.slot_count;
            if (replacement->kind == HookKind::onexit) {
                result.imports_onexit = true;
            } else if (is_heap_hook(replacement->kind)) {
                ++result.heap_slot_count;
            }
        }
        return true;
    });
    // All or none: a module with malloc hooked but free not would report false leaks.
    if (result.slot_count == 0) {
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

bool has_unknown_heap_import(const unsigned char* base, const HookTable& table) {
    // A module without the HeapAlloc hook keeps the raw function, which is known all the same.
    const HookTable all_hooks{table.entries, table.count, true, table.is_exe};
    bool found = false;
    for_each_named_import(base, [&](const NamedImport& import) {
        found = is_heap_import(import) &&
                find_replacement(all_hooks, &Replacement::original, *import.slot) == nullptr &&
                find_replacement(all_hooks, &Replacement::hook, *import.slot) == nullptr;
        return !found;
    });
    return found;
}

}  // namespace mlt::runtime
