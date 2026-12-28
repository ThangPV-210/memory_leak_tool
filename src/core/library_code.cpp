#include "core/library_code.h"

#include <cstddef>

namespace mlt::core {

namespace {

// Statically linked CRT and STL code, matched in lower case against PDB source paths.
// Some of these paths are relative, so they start without a backslash.
constexpr std::string_view library_source_markers[] = {"\\vctools\\crt\\", "minkernel\\crts\\",
                                                       "vccrt\\vcruntime\\", "\\vc\\tools\\msvc\\",
                                                       "\\windows kits\\"};
constexpr std::string_view crt_module_prefixes[] = {"ucrtbase", "vcruntime", "msvcp", "concrt"};

template <class Char>
bool starts_with_lower(std::basic_string_view<Char> text, std::string_view marker) {
    if (text.size() < marker.size()) {
        return false;
    }
    for (std::size_t index = 0; index < marker.size(); ++index) {
        const Char ch = text[index];
        if ((ch >= 'A' && ch <= 'Z' ? static_cast<Char>(ch + 32) : ch) != marker[index]) {
            return false;
        }
    }
    return true;
}

template <class Char>
bool has_crt_prefix(std::basic_string_view<Char> name) {
    for (const std::string_view prefix : crt_module_prefixes) {
        if (starts_with_lower(name, prefix)) {
            return true;
        }
    }
    return false;
}

}  // namespace

bool is_library_source(std::string_view file) {
    for (std::size_t start = 0; start < file.size(); ++start) {
        for (const std::string_view marker : library_source_markers) {
            if (starts_with_lower(file.substr(start), marker)) {
                return true;
            }
        }
    }
    return false;
}

bool is_crt_module_name(std::string_view name) { return has_crt_prefix(name); }

bool is_crt_module_name(std::wstring_view name) { return has_crt_prefix(name); }

}  // namespace mlt::core
