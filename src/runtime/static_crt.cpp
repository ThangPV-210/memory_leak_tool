#include "runtime/static_crt.h"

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
    const bool is_whole = for_each_named_import(base, [&](const NamedImport& import) {
        for (std::size_t index = 0; index < std::size(static_startup_imports); ++index) {
            is_imported[index] = is_imported[index] || import.name == static_startup_imports[index];
        }
        return import.name != shared_startup_import;
    });
    if (!is_whole) {
        return false;
    }
    for (const bool imported : is_imported) {
        if (!imported) {
            return false;
        }
    }
    return true;
}

}  // namespace mlt::runtime
