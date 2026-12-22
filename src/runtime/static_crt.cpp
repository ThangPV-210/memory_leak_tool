#include "runtime/static_crt.h"

#include <windows.h>

#include <cstddef>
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
    for (const auto* descriptor = find_import_descriptors(base);
         descriptor != nullptr && descriptor->Name != 0; ++descriptor) {
        // Without this table the loader has overwritten the names with addresses.
        if (descriptor->OriginalFirstThunk == 0) {
            continue;
        }
        for (const auto* thunk =
                 reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + descriptor->OriginalFirstThunk);
             thunk->u1.AddressOfData != 0; ++thunk) {
            if (IMAGE_SNAP_BY_ORDINAL64(thunk->u1.Ordinal)) {
                continue;
            }
            const std::string_view name =
                reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + thunk->u1.AddressOfData)->Name;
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
