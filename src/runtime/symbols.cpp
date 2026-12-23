#include "runtime/symbols.h"

#include <windows.h>

#include <dbghelp.h>

#include <cstddef>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <optional>
#include <string_view>

#include "core/hash.h"
#include "core/raw_allocator.h"
#include "runtime/exit_gate.h"
#include "runtime/iat_patch.h"
#include "runtime/registry.h"
#include "runtime/shutdown_lock.h"

namespace mlt::runtime {

namespace {

constexpr DWORD max_path_length = 1024;
constexpr ULONG max_symbol_name = 512;
constexpr std::size_t string_chunk_size = 64 * 1024;
constexpr std::size_t initial_cache_capacity = 1024;
constexpr std::size_t max_seen_modules = 1024;
constexpr int max_refresh_tries = 20;

// Statically linked CRT and STL code, matched in lower case against PDB source paths.
constexpr std::string_view library_source_markers[] = {"\\vctools\\crt\\", "\\minkernel\\crts\\",
                                                       "\\vc\\tools\\msvc\\", "\\windows kits\\"};
constexpr std::wstring_view crt_module_prefixes[] = {L"ucrtbase", L"vcruntime", L"msvcp",
                                                     L"concrt"};

struct DbgHelp {
    decltype(&SymGetOptions) get_options;
    decltype(&SymSetOptions) set_options;
    decltype(&SymInitializeW) initialize;
    decltype(&SymRefreshModuleList) refresh_modules;
    decltype(&SymFromAddrW) from_address;
    decltype(&SymGetLineFromAddrW64) line_from_address;
    decltype(&SymGetModuleInfoW64) module_info;
};

struct ModuleRange {
    std::uintptr_t base;
    std::uintptr_t size;
};

struct CacheSlot {
    std::uintptr_t address;  // 0 marks an empty slot.
    ResolvedFrame frame;
};

SRWLOCK symbol_lock = SRWLOCK_INIT;
bool init_attempted = false;
// Set at exit, where a DLL load could wait forever for the loader lock.
bool loading_stopped = false;
DbgHelp dbghelp{};
// A duplicated handle gives mlt its own DbgHelp session, apart from any the user opened.
HANDLE symbol_process = nullptr;
// Set while DbgHelp does not know every loaded module.
std::optional<DWORD> symbol_error;
HMODULE self_module = nullptr;
// Modules load_module has seen.
ModuleRange seen_modules[max_seen_modules];
std::size_t seen_module_count = 0;
wchar_t windows_dir[MAX_PATH];
UINT windows_dir_length = 0;

CacheSlot* cache = nullptr;
std::size_t cache_capacity = 0;
std::size_t cache_size = 0;
char* string_chunk = nullptr;
std::size_t string_chunk_used = 0;

template <class Function>
bool load_function(HMODULE module, const char* name, Function& function) {
    function = reinterpret_cast<Function>(GetProcAddress(module, name));
    return function != nullptr;
}

// By full path, since the bare name gives the copy that the program may have loaded.
HMODULE load_system_dbghelp() {
    constexpr std::wstring_view file_name = L"\\dbghelp.dll";
    wchar_t path[MAX_PATH];
    const UINT length = GetSystemDirectoryW(path, MAX_PATH);
    if (length == 0 || length + file_name.size() >= MAX_PATH) {
        return nullptr;
    }
    path[length + file_name.copy(path + length, file_name.size())] = L'\0';
    return LoadLibraryExW(path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
}

bool load_dbghelp() {
    const HMODULE module = load_system_dbghelp();
    return module != nullptr && load_function(module, "SymGetOptions", dbghelp.get_options) &&
           load_function(module, "SymSetOptions", dbghelp.set_options) &&
           load_function(module, "SymInitializeW", dbghelp.initialize) &&
           load_function(module, "SymRefreshModuleList", dbghelp.refresh_modules) &&
           load_function(module, "SymFromAddrW", dbghelp.from_address) &&
           load_function(module, "SymGetLineFromAddrW64", dbghelp.line_from_address) &&
           load_function(module, "SymGetModuleInfoW64", dbghelp.module_info);
}

void init_symbols() {
    init_attempted = true;
    windows_dir_length = GetSystemWindowsDirectoryW(windows_dir, MAX_PATH);
    if (windows_dir_length >= MAX_PATH) {
        windows_dir_length = 0;
    }
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&init_symbols), &self_module);
    if (!load_dbghelp()) {
        symbol_error = GetLastError();
        return;
    }
    HANDLE process = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &process, 0,
                         FALSE, DUPLICATE_SAME_ACCESS)) {
        symbol_error = GetLastError();
        return;
    }
    dbghelp.set_options(dbghelp.get_options() | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS |
                        SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    if (!dbghelp.initialize(process, nullptr, FALSE)) {
        symbol_error = GetLastError();
        CloseHandle(process);
        return;
    }
    symbol_process = process;
}

// Windows fails to list the modules when another thread loads or unloads a DLL meanwhile.
void refresh_modules() {
    for (int tries = 0; tries < max_refresh_tries; ++tries) {
        if (dbghelp.refresh_modules(symbol_process)) {
            symbol_error.reset();
            return;
        }
        symbol_error = GetLastError();
    }
}

// Copies into a never-freed chunk; cached frames keep pointing at it.
const char* store_string(std::string_view text) {
    const std::size_t needed = text.size() + 1;
    if (text.empty() || needed > string_chunk_size) {
        return "";
    }
    if (string_chunk == nullptr || string_chunk_used + needed > string_chunk_size) {
        const core::RawAllocator allocator = heap_allocator();
        auto* fresh = static_cast<char*>(allocator.allocate(string_chunk_size, allocator.context));
        if (fresh == nullptr) {
            return "";
        }
        string_chunk = fresh;
        string_chunk_used = 0;
    }
    char* stored = string_chunk + string_chunk_used;
    std::memcpy(stored, text.data(), text.size());
    stored[text.size()] = '\0';
    string_chunk_used += needed;
    return stored;
}

const char* store_wide(const wchar_t* text, std::size_t length) {
    char utf8[max_path_length * 3];
    const int utf8_length = WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), utf8,
                                                static_cast<int>(sizeof(utf8)), nullptr, nullptr);
    return store_string({utf8, utf8_length > 0 ? static_cast<std::size_t>(utf8_length) : 0});
}

bool is_windows_path(const wchar_t* path, DWORD length) {
    return windows_dir_length != 0 && length > windows_dir_length &&
           path[windows_dir_length] == L'\\' &&
           CompareStringOrdinal(path, static_cast<int>(windows_dir_length), windows_dir,
                                static_cast<int>(windows_dir_length), TRUE) == CSTR_EQUAL;
}

bool is_crt_module(std::wstring_view name) {
    for (const std::wstring_view prefix : crt_module_prefixes) {
        if (name.size() >= prefix.size() &&
            CompareStringOrdinal(name.data(), static_cast<int>(prefix.size()), prefix.data(),
                                 static_cast<int>(prefix.size()), TRUE) == CSTR_EQUAL) {
            return true;
        }
    }
    return false;
}

char to_lower_ascii(char ch) { return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + 32) : ch; }

bool contains_lower(std::string_view text, std::string_view lower_marker) {
    if (text.size() < lower_marker.size()) {
        return false;
    }
    for (std::size_t start = 0; start + lower_marker.size() <= text.size(); ++start) {
        std::size_t matched = 0;
        while (matched < lower_marker.size() &&
               to_lower_ascii(text[start + matched]) == lower_marker[matched]) {
            ++matched;
        }
        if (matched == lower_marker.size()) {
            return true;
        }
    }
    return false;
}

bool is_library_source(std::string_view file) {
    for (const std::string_view marker : library_source_markers) {
        if (contains_lower(file, marker)) {
            return true;
        }
    }
    return false;
}

void resolve_symbol(std::uintptr_t address, ResolvedFrame& frame) {
    // The return address points past the call; step back into it.
    const DWORD64 lookup = address - 1;
    alignas(SYMBOL_INFOW) unsigned char
        symbol_storage[sizeof(SYMBOL_INFOW) + max_symbol_name * sizeof(wchar_t)];
    auto* const symbol = reinterpret_cast<SYMBOL_INFOW*>(symbol_storage);
    std::memset(symbol, 0, sizeof(SYMBOL_INFOW));
    symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
    symbol->MaxNameLen = max_symbol_name;
    DWORD64 symbol_displacement = 0;
    if (dbghelp.from_address(symbol_process, lookup, &symbol_displacement, symbol)) {
        const ULONG name_length =
            symbol->NameLen < max_symbol_name ? symbol->NameLen : max_symbol_name - 1;
        frame.function = store_wide(symbol->Name, name_length);
    }
    IMAGEHLP_LINEW64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD line_displacement = 0;
    if (dbghelp.line_from_address(symbol_process, lookup, &line_displacement, &line) &&
        line.FileName != nullptr) {
        frame.file = store_wide(line.FileName, std::wcslen(line.FileName));
        frame.line = line.LineNumber;
        frame.is_library = is_library_source(frame.file);
    }
}

HMODULE module_at(std::uintptr_t address) {
    HMODULE module = nullptr;
    const DWORD flags =
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    return GetModuleHandleExW(flags, reinterpret_cast<LPCWSTR>(address), &module) ? module
                                                                                  : nullptr;
}

// Copies, since another thread may unload the module meanwhile.
bool read_image_headers(HMODULE module, IMAGE_NT_HEADERS& headers) {
    const HANDLE process = GetCurrentProcess();
    const auto* const base = reinterpret_cast<const unsigned char*>(module);
    IMAGE_DOS_HEADER dos_header{};
    return ReadProcessMemory(process, base, &dos_header, sizeof(dos_header), nullptr) &&
           ReadProcessMemory(process, base + dos_header.e_lfanew, &headers, sizeof(headers),
                             nullptr);
}

// Also false when another DLL has taken the address range since the PDB was loaded.
bool has_loaded_pdb(HMODULE module, const wchar_t* path) {
    IMAGEHLP_MODULEW64 info{};
    info.SizeOfStruct = sizeof(info);
    const auto base = reinterpret_cast<std::uintptr_t>(module);
    IMAGE_NT_HEADERS headers{};
    return dbghelp.module_info(symbol_process, base, &info) && info.SymType != SymDeferred &&
           read_image_headers(module, headers) && info.BaseOfImage == base &&
           info.ImageSize == headers.OptionalHeader.SizeOfImage &&
           info.TimeDateStamp == headers.FileHeader.TimeDateStamp &&
           // DbgHelp cuts a long path; two DLLs linked in one second differ only here.
           _wcsnicmp(info.ImageName, path, std::size(info.ImageName) - 1) == 0;
}

ResolvedFrame resolve_uncached(std::uintptr_t address, bool use_dbghelp) {
    ResolvedFrame frame{"", "", "", 0, address, false};
    const HMODULE module = module_at(address);
    wchar_t path[max_path_length];
    DWORD path_length = 0;
    if (module != nullptr) {
        path_length = GetModuleFileNameW(module, path, max_path_length);
    }
    if (path_length == 0 || path_length >= max_path_length) {
        return frame;
    }
    DWORD name_start = 0;
    for (DWORD index = 0; index < path_length; ++index) {
        if (path[index] == L'\\' || path[index] == L'/') {
            name_start = index + 1;
        }
    }
    const std::wstring_view module_name(path + name_start, path_length - name_start);
    frame.module_name = store_wide(module_name.data(), module_name.size());
    frame.offset = address - reinterpret_cast<std::uintptr_t>(module);
    // Library modules skip DbgHelp, so system PDBs are never loaded or downloaded.
    frame.is_library =
        module == self_module || is_windows_path(path, path_length) || is_crt_module(module_name);
    if (use_dbghelp && !frame.is_library && symbol_process != nullptr &&
        (!loading_stopped || has_loaded_pdb(module, path))) {
        resolve_symbol(address, frame);
    }
    return frame;
}

CacheSlot* probe(CacheSlot* slots, std::size_t capacity, std::uintptr_t address) {
    std::size_t index = static_cast<std::size_t>(core::mix64(address)) & (capacity - 1);
    while (slots[index].address != 0 && slots[index].address != address) {
        index = (index + 1) & (capacity - 1);
    }
    return &slots[index];
}

bool grow_cache() {
    const core::RawAllocator allocator = heap_allocator();
    const std::size_t new_capacity =
        cache_capacity == 0 ? initial_cache_capacity : cache_capacity * 2;
    auto* const new_cache =
        static_cast<CacheSlot*>(core::allocate_zeroed(allocator, new_capacity, sizeof(CacheSlot)));
    if (new_cache == nullptr) {
        return false;
    }
    for (std::size_t index = 0; index < cache_capacity; ++index) {
        if (cache[index].address != 0) {
            *probe(new_cache, new_capacity, cache[index].address) = cache[index];
        }
    }
    if (cache != nullptr) {
        allocator.deallocate(cache, allocator.context);
    }
    cache = new_cache;
    cache_capacity = new_capacity;
    return true;
}

// A full cache that cannot grow only costs a repeated lookup.
void cache_frame(std::uintptr_t address, const ResolvedFrame& frame) {
    if ((cache_size + 1) * 2 > cache_capacity && !grow_cache()) {
        return;
    }
    *probe(cache, cache_capacity, address) = {address, frame};
    ++cache_size;
}

}  // namespace

SymbolSession::SymbolSession(bool cache_only, SymbolWait wait)
    : is_open_(TryAcquireSRWLockExclusive(&symbol_lock) != 0), cache_only_(cache_only) {
    if (!is_open_ && wait == SymbolWait::until_free) {
        AcquireSRWLockExclusive(&symbol_lock);
        is_open_ = true;
    }
    if (!is_open_ || cache_only_) {
        return;
    }
    if (!init_attempted) {
        init_symbols();
    }
    if (symbol_process != nullptr && !loading_stopped) {
        refresh_modules();
    }
}

SymbolSession::~SymbolSession() {
    if (is_open_) {
        ReleaseSRWLockExclusive(&symbol_lock);
    }
}

std::optional<std::uint32_t> SymbolSession::error() const { return symbol_error; }

ResolvedFrame SymbolSession::resolve(const void* frame) {
    const auto address = reinterpret_cast<std::uintptr_t>(frame);
    if (cache != nullptr) {
        const CacheSlot* const cached = probe(cache, cache_capacity, address);
        if (cached->address == address) {
            return cached->frame;
        }
    }
    const ResolvedFrame resolved = resolve_uncached(address, !cache_only_);
    // After an error, a later session may still find the name.
    if (!cache_only_ && (!symbol_error || resolved.is_library || *resolved.function != '\0')) {
        cache_frame(address, resolved);
    }
    return resolved;
}

void SymbolSession::load_module(const void* frame) {
    const auto address = reinterpret_cast<std::uintptr_t>(frame);
    for (std::size_t index = 0; index < seen_module_count; ++index) {
        if (address - seen_modules[index].base < seen_modules[index].size) {
            return;
        }
    }
    const HMODULE module = module_at(address);
    IMAGE_NT_HEADERS headers{};
    if (module == nullptr || !read_image_headers(module, headers)) {
        return;
    }
    if (seen_module_count < max_seen_modules) {
        seen_modules[seen_module_count++] = {reinterpret_cast<std::uintptr_t>(module),
                                             headers.OptionalHeader.SizeOfImage};
    }
    resolve(frame);
}

void SymbolSession::stop_loading() {
    // Global destructors of the exe may still leak.
    const HMODULE exe = GetModuleHandleW(nullptr);
    IMAGE_NT_HEADERS headers{};
    if (read_image_headers(exe, headers)) {
        load_module(reinterpret_cast<const unsigned char*>(exe) +
                    headers.OptionalHeader.AddressOfEntryPoint + 1);
    }
    loading_stopped = true;
}

void preload_dbghelp_imports() {
    if (holds_loader_lock()) {
        return;
    }
    const HMODULE module = load_system_dbghelp();
    if (module == nullptr) {
        return;
    }
    const auto* const base = reinterpret_cast<const unsigned char*>(module);
    for (auto* import = find_import_descriptors(base); import != nullptr && import->Name != 0;
         ++import) {
        const auto* const name = reinterpret_cast<const char*>(base + import->Name);
        HMODULE kept = nullptr;
        // A program with its own dbghelp.dll often brings its own dbgcore.dll too.
        if (_stricmp(name, "dbgcore.dll") != 0) {
            GetModuleHandleExA(0, name, &kept);
        }
    }
    // Kept loaded, it would answer the program's own LoadLibrary("dbghelp.dll").
    FreeLibrary(module);
}

bool reclaim_symbol_lock() { return reclaim_lock(symbol_lock); }

}  // namespace mlt::runtime
