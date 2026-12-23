#include "runtime/static_crt.h"

#include <windows.h>

#include <cstddef>
#include <cstring>
#include <iterator>
#include <string_view>

#include "runtime/iat_patch.h"

namespace mlt::runtime {

namespace {

// Code page setup of the CRT startup; linked even into an empty main or with malloc replaced.
constexpr std::string_view static_startup_imports[] = {"GetACP", "GetOEMCP", "GetCPInfo",
                                                       "IsValidCodePage"};
// Imported by the startup code of every /MD and /MDd module.
constexpr std::string_view shared_startup_import = "_initterm";

}  // namespace

bool links_static_crt(const unsigned char* base) {
    bool is_imported[std::size(static_startup_imports)] = {};
    const IMAGE_IMPORT_DESCRIPTOR* descriptor = find_import_descriptors(base);
    if (descriptor == nullptr) {
        return false;
    }
    const auto* const dos_header = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const IMAGE_OPTIONAL_HEADER64& header =
        reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos_header->e_lfanew)->OptionalHeader;
    for (; descriptor->Name != 0; ++descriptor) {
        // The loader accepts a missing or broken name table, so nothing in it can be trusted.
        if (descriptor->OriginalFirstThunk < header.SizeOfHeaders ||
            descriptor->OriginalFirstThunk >= header.SizeOfImage) {
            continue;
        }
        for (std::size_t thunk_offset = descriptor->OriginalFirstThunk;;
             thunk_offset += sizeof(IMAGE_THUNK_DATA64)) {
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
            const char* const name_text = reinterpret_cast<const char*>(base + name_offset);
            const std::string_view name(name_text,
                                        strnlen(name_text, header.SizeOfImage - name_offset));
            if (name == shared_startup_import) {
                return false;
            }
            for (std::size_t index = 0; index < std::size(static_startup_imports); ++index) {
                is_imported[index] = is_imported[index] || name == static_startup_imports[index];
            }
        }
    }
    for (const bool imported : is_imported) {
        if (!imported) {
            return false;
        }
    }
    return true;
}

}  // namespace mlt::runtime
