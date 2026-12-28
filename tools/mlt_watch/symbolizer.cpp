#include "symbolizer.h"

#include <dbghelp.h>

#include <cstring>

#include "core/library_code.h"

namespace mlt::watch {

namespace {

constexpr ULONG max_symbol_name = 512;

std::wstring file_name_of(const std::wstring& path) {
    const std::size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring windows_directory() {
    wchar_t path[MAX_PATH];
    const UINT length = GetSystemWindowsDirectoryW(path, MAX_PATH);
    return length < MAX_PATH ? std::wstring(path, length) : std::wstring();
}

bool is_below(const std::wstring& path, const std::wstring& directory) {
    return !directory.empty() && path.size() > directory.size() &&
           path[directory.size()] == L'\\' &&
           CompareStringOrdinal(path.c_str(), static_cast<int>(directory.size()), directory.c_str(),
                                static_cast<int>(directory.size()), TRUE) == CSTR_EQUAL;
}

std::string hex(std::uint64_t value) {
    char text[24];
    sprintf_s(text, "0x%llx", static_cast<unsigned long long>(value));
    return text;
}

}  // namespace

std::string to_utf8(const std::wstring& text) {
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    std::string utf8(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), length,
                        nullptr, nullptr);
    return utf8;
}

Symbolizer::Symbolizer(HANDLE process) : process_(process), windows_dir_(windows_directory()) {
    SymSetOptions(SymGetOptions() | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES |
                  SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);
    is_ready_ = SymInitializeW(process_, nullptr, FALSE) != FALSE;
}

Symbolizer::~Symbolizer() {
    if (is_ready_) {
        SymCleanup(process_);
    }
}

void Symbolizer::add_scan(const core::WatchScan& scan) {
    for (const core::WatchModule& module : scan.modules) {
        add_module(module);
    }
    for (const core::WatchStack& stack : scan.stacks) {
        std::vector<StackFrame>& frames = stacks_[stack.stack_id];
        frames.clear();
        for (const std::uint64_t address : stack.frames) {
            frames.push_back({address, find_module(address)});
        }
    }
}

void Symbolizer::add_module(const core::WatchModule& module) {
    const std::size_t known = find_module(module.base);
    if (known != no_module && modules_[known].base == module.base &&
        modules_[known].size == module.size && modules_[known].path == module.path) {
        return;
    }
    const std::wstring name = file_name_of(module.path);
    const bool is_library = _wcsicmp(name.c_str(), L"mlt.dll") == 0 ||
                            core::is_crt_module_name(name) || is_below(module.path, windows_dir_);
    modules_.push_back({module.base, module.size, module.path, false, is_library});
}

std::size_t Symbolizer::find_module(std::uint64_t address) const {
    for (std::size_t index = modules_.size(); index-- > 0;) {
        if (modules_[index].holds(address)) {
            return index;
        }
    }
    return no_module;
}

void Symbolizer::load(Module& module) {
    if (module.is_loaded) {
        return;
    }
    for (Module& other : modules_) {
        if (other.is_loaded && (other.holds(module.base) || module.holds(other.base))) {
            SymUnloadModule64(process_, other.base);
            other.is_loaded = false;
        }
    }
    SymLoadModuleExW(process_, nullptr, module.path.c_str(), nullptr, module.base,
                     static_cast<DWORD>(module.size), nullptr, 0);
    module.is_loaded = true;
}

SourceFrame Symbolizer::resolve_frame(const StackFrame& frame) {
    SourceFrame result;
    if (frame.module_index == no_module) {
        result.text = hex(frame.address & core::watch_address_mask);
        return result;
    }
    Module& module = modules_[frame.module_index];
    const std::string module_name = to_utf8(file_name_of(module.path));
    result.is_library = module.is_library;
    result.text = module_name + '+' + hex(frame.address - module.base);
    // The PDBs of library modules are never loaded or downloaded.
    if (module.is_library || !is_ready_) {
        return result;
    }
    load(module);
    // The return address points past the call; step back into it.
    const DWORD64 lookup = frame.address - 1;
    alignas(SYMBOL_INFOW) unsigned char
        storage[sizeof(SYMBOL_INFOW) + max_symbol_name * sizeof(wchar_t)] = {};
    auto* const symbol = reinterpret_cast<SYMBOL_INFOW*>(storage);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
    symbol->MaxNameLen = max_symbol_name;
    DWORD64 symbol_displacement = 0;
    std::string function;
    if (SymFromAddrW(process_, lookup, &symbol_displacement, symbol)) {
        function = to_utf8(symbol->Name);
        result.text = module_name + '!' + function;
    }
    IMAGEHLP_LINEW64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD line_displacement = 0;
    if (SymGetLineFromAddrW64(process_, lookup, &line_displacement, &line) &&
        line.FileName != nullptr) {
        result.file = to_utf8(line.FileName);
        result.line = line.LineNumber;
        result.is_library = core::is_library_source(result.file);
        result.text = to_utf8(file_name_of(line.FileName)) + '(' + std::to_string(result.line) +
                      ')' + (function.empty() ? "" : ' ' + function);
    }
    return result;
}

std::vector<SourceFrame> Symbolizer::resolve(std::uint32_t stack_id) {
    std::vector<SourceFrame> resolved;
    for (const StackFrame& frame : stacks_[stack_id]) {
        resolved.push_back(resolve_frame(frame));
    }
    return resolved;
}

}  // namespace mlt::watch
