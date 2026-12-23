#include "core/crt_owner.h"

#include <cstring>

namespace mlt::core {

namespace {

// The header of a block in the debug CRT, as crtdbg.h leaves it undocumented.
struct DebugHeader {
    void* next;
    void* previous;
    const char* file;
    int line;
    int block_use;
    std::size_t data_size;
    long request;
    unsigned char guard[4];
};
static_assert(sizeof(DebugHeader) + sizeof(DebugHeader::guard) == debug_block_overhead);

constexpr unsigned char guard_byte = 0xFD;
// _FREE_BLOCK: the program freed it, but _CRTDBG_DELAY_FREE_MEM_DF keeps the memory.
constexpr int freed_use = 3;
constexpr int crt_use = 2;

constexpr std::string_view allocator_sources[] = {
    "\\ucrt\\src\\appcrt\\heap\\", "\\vcstartup\\src\\heap\\", "\\corecrt_internal_win32_buffer.h",
    "\\internal_shared.h"};
constexpr std::string_view header_sources[] = {"\\stl\\inc\\", "\\windows kits\\",
                                               "\\vc\\tools\\msvc\\"};
constexpr std::string_view crt_sources[] = {"minkernel\\crts\\", "\\vctools\\crt\\"};

// Functions that return a new block to their caller, by source file.
constexpr std::string_view giving_sources[] = {
    "\\strdup.cpp", "\\wcsdup.cpp",  "\\mbsdup.cpp",        "\\getcwd.cpp",  "\\fullpath.cpp",
    "\\getenv.cpp", "\\tempnam.cpp", "\\std_exception.cpp", "\\excptptr.cpp"};
constexpr std::string_view giving_functions[] = {"_create_locale", "_wcreate_locale",
                                                 "_get_current_locale"};

// Functions that store the block they allocate in the CRT's own state.
constexpr std::string_view keeping_functions[] = {
    "__acrt_allocate_buffer_for_argv",
    "__acrt_initialize_stdio",
    "__acrt_lowio_create_handle_array",
    "__acrt_stdio_allocate_buffer_nolock",
    "__acrt_stdio_begin_temporary_buffering_nolock",
    "common_set_variable_in_environment_nolock",
    "copy_environment",
    "create_environment",
    "create_environment_string",
    "find_or_allocate_unused_stream_nolock",
    "internal_get_ptd_head_slow",
    "set_variable_in_other_environment",
    "setmbcp_internal",
};

// The table of atexit handlers is allocated in a lambda.
constexpr std::string_view keeping_sources[] = {"\\onexit.cpp"};

// Public functions whose blocks all stay in the CRT.
constexpr std::string_view keeping_entries[] = {
    "_configthreadlocale",
    "_crt_at_quick_exit",
    "_crt_atexit",
    "_onexit",
    "_putenv",
    "_putenv_s",
    "_wputenv",
    "_wputenv_s",
    "_wsetlocale",
    "at_quick_exit",
    "atexit",
    "setlocale",
    "signal",
    "_beginthread",
    "_beginthreadex",
};
// Names with these prefixes are out of reach of user code.
constexpr std::string_view internal_prefixes[] = {"__acrt_", "__scrt_", "__vcrt_",
                                                  "std::`dynamic initializer for"};
// The state behind std::locale, partly in headers.
constexpr std::string_view locale_names[] = {"std::locale", "std::_Locinfo", "std::_Yarn"};

constexpr std::string_view runner_functions[] = {
    "_initterm",   "_initterm_e", "thread_start", "_execute_onexit_table",
    "common_exit", "invoke_main", "qsort",        "qsort_s",
    "bsearch",     "bsearch_s",   "_lfind",       "_lsearch"};
constexpr std::string_view runner_prefixes[] = {"__scrt_common_main", "__dyn_tls_", "dllmain_"};

char to_lower_ascii(char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + 32) : ch; }

bool matches_at(std::string_view text, std::size_t start, std::string_view lower_marker) {
    for (std::size_t index = 0; index < lower_marker.size(); ++index) {
        if (to_lower_ascii(text[start + index]) != lower_marker[index]) {
            return false;
        }
    }
    return true;
}

template <std::size_t count>
bool contains_any(std::string_view text, const std::string_view (&lower_markers)[count]) {
    for (const std::string_view marker : lower_markers) {
        for (std::size_t start = 0; start + marker.size() <= text.size(); ++start) {
            if (matches_at(text, start, marker)) {
                return true;
            }
        }
    }
    return false;
}

template <std::size_t count>
bool ends_with_any(std::string_view text, const std::string_view (&lower_endings)[count]) {
    for (const std::string_view ending : lower_endings) {
        if (text.size() >= ending.size() && matches_at(text, text.size() - ending.size(), ending)) {
            return true;
        }
    }
    return false;
}

bool starts_with(std::string_view text, std::string_view prefix) {
    return text.substr(0, prefix.size()) == prefix;
}

template <std::size_t count>
bool starts_with_any(std::string_view text, const std::string_view (&prefixes)[count]) {
    for (const std::string_view prefix : prefixes) {
        if (starts_with(text, prefix)) {
            return true;
        }
    }
    return false;
}

// Ignores template arguments.
template <std::size_t count>
bool is_any(std::string_view function, const std::string_view (&names)[count]) {
    const std::string_view plain_name = function.substr(0, function.find('<', 1));
    for (const std::string_view name : names) {
        if (plain_name == name) {
            return true;
        }
    }
    return false;
}

bool is_locale_state(std::string_view function) {
    for (const std::string_view name : locale_names) {
        if (starts_with(function, name) &&
            (function.size() == name.size() || function[name.size()] == ':' ||
             function[name.size()] == '<')) {
            return true;
        }
    }
    return false;
}

bool keeps_block(const CodeFrame& allocating) {
    return is_any(allocating.function, keeping_functions) ||
           ends_with_any(allocating.file, keeping_sources);
}

BlockOwner owner_of(const CodeFrame& entry) {
    if (ends_with_any(entry.file, giving_sources) || is_any(entry.function, giving_functions)) {
        return BlockOwner::user;
    }
    if (is_any(entry.function, keeping_entries) ||
        starts_with_any(entry.function, internal_prefixes) || is_locale_state(entry.function)) {
        return BlockOwner::crt;
    }
    // A function on neither list may have given the block to the user.
    return BlockOwner::unknown;
}

}  // namespace

bool parse_debug_block(const void* block, std::size_t size, DebugBlock& parsed) {
    if (size < debug_block_overhead) {
        return false;
    }
    DebugHeader header;
    std::memcpy(&header, block, sizeof(header));
    if (header.data_size != size - debug_block_overhead) {
        return false;
    }
    const unsigned char* const tail =
        static_cast<const unsigned char*>(block) + sizeof(header) + header.data_size;
    for (std::size_t index = 0; index < sizeof(header.guard); ++index) {
        if (header.guard[index] != guard_byte || tail[index] != guard_byte) {
            return false;
        }
    }
    const int block_use = header.block_use & 0xFFFF;
    const bool is_held = block_use == crt_use || block_use == freed_use;
    parsed = {header.data_size, is_held ? BlockOwner::crt : BlockOwner::user};
    return true;
}

CodeOrigin origin_of(const CodeFrame& frame) {
    if (is_locale_state(frame.function)) {
        return CodeOrigin::crt;
    }
    if (starts_with(frame.function, "operator new")) {
        return CodeOrigin::allocator;
    }
    if (frame.file.empty()) {
        return CodeOrigin::unknown;
    }
    if (contains_any(frame.file, allocator_sources)) {
        return CodeOrigin::allocator;
    }
    if (contains_any(frame.file, header_sources)) {
        return CodeOrigin::header;
    }
    if (!contains_any(frame.file, crt_sources)) {
        return CodeOrigin::user;
    }
    return is_any(frame.function, runner_functions) ||
                   starts_with_any(frame.function, runner_prefixes)
               ? CodeOrigin::runner
               : CodeOrigin::crt;
}

bool OwnerSearch::decide(BlockOwner owner) {
    owner_ = owner;
    is_decided_ = true;
    return true;
}

bool OwnerSearch::add(const CodeFrame& frame, bool calls_next) {
    if (is_decided_) {
        return true;
    }
    // Past the function that allocates, a lost frame cannot have been the user's.
    lost_frame_ = lost_frame_ || (!has_entry_ && !calls_next);
    switch (origin_of(frame)) {
        // The CRT has such helpers between its own functions too.
        case CodeOrigin::allocator:
            return false;
        case CodeOrigin::header:
            return has_entry_ ? decide(finish()) : false;
        case CodeOrigin::crt:
            if (lost_frame_) {
                return decide(BlockOwner::unknown);
            }
            if (!has_entry_) {
                has_entry_ = true;
                // Such a block stays in the CRT, whoever called.
                if (keeps_block(frame)) {
                    return decide(BlockOwner::crt);
                }
            }
            entry_ = frame;
            return false;
        case CodeOrigin::user:
            return decide(has_entry_ ? finish() : BlockOwner::user);
        case CodeOrigin::runner:
        case CodeOrigin::unknown:
            break;
    }
    return decide(finish());
}

BlockOwner OwnerSearch::finish() {
    if (is_decided_) {
        return owner_;
    }
    return has_entry_ ? owner_of(entry_) : BlockOwner::unknown;
}

}  // namespace mlt::core
