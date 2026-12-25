#include "symbolizer.h"

#include <intrin.h>

#include <gtest/gtest.h>

#include <string>
#include <vector>

using mlt::core::WatchModule;
using mlt::core::WatchScan;
using mlt::watch::SourceFrame;
using mlt::watch::Symbolizer;

namespace {

// Where the scans say a module was loaded; no process has to exist for it.
constexpr std::uint64_t shared_base = 0x7000'0000'0000;
constexpr std::uint64_t module_size = 0x1000'0000;

const void* volatile return_address = nullptr;

__declspec(noinline) void remember_return_address() { return_address = _ReturnAddress(); }

// Returns the line of the call; its return address already belongs to the line after it.
__declspec(noinline) int call_on_known_line() {
    constexpr int call_line = __LINE__ + 1;
    remember_return_address();
    return call_line;
}

std::wstring path_of(HMODULE module) {
    wchar_t path[MAX_PATH];
    return {path, GetModuleFileNameW(module, path, MAX_PATH)};
}

std::uint64_t offset_in(HMODULE module, const void* address) {
    return reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(module);
}

// Maps a DLL without running it.
class MappedDll {
public:
    explicit MappedDll(const wchar_t* name)
        : module_(LoadLibraryExW(name, nullptr, DONT_RESOLVE_DLL_REFERENCES)) {}
    ~MappedDll() { FreeLibrary(module_); }
    MappedDll(const MappedDll&) = delete;
    MappedDll& operator=(const MappedDll&) = delete;

    std::wstring path() const { return path_of(module_); }
    std::uint64_t offset_of(const char* name) const {
        return offset_in(module_, reinterpret_cast<const void*>(GetProcAddress(module_, name)));
    }

private:
    HMODULE module_;
};

// A scan with one module at shared_base and one stack with one frame in it.
WatchScan scan_of(const std::wstring& path, std::uint32_t stack_id, std::uint64_t offset) {
    WatchScan scan{};
    scan.modules.push_back(WatchModule{shared_base, module_size, path});
    scan.stacks.push_back({stack_id, {shared_base + offset}});
    return scan;
}

class SymbolizerTest : public testing::Test {
protected:
    SourceFrame resolve(std::uint32_t stack_id) { return symbolizer_.resolve(stack_id).at(0); }

    Symbolizer symbolizer_{this};
};

}  // namespace

TEST_F(SymbolizerTest, NamesTheLineOfTheCallNotOfTheReturn) {
    const int call_line = call_on_known_line();
    const HMODULE own_module = GetModuleHandleW(nullptr);
    symbolizer_.add_scan(
        scan_of(path_of(own_module), 1, offset_in(own_module, const_cast<void*>(return_address))));
    EXPECT_EQ(resolve(1).line, static_cast<std::uint32_t>(call_line));
    EXPECT_NE(resolve(1).text.find("call_on_known_line"), std::string::npos) << resolve(1).text;
}

TEST_F(SymbolizerTest, ADllAtTheAddressOfAnEarlierOneDoesNotMixTheirNames) {
    call_on_known_line();
    const HMODULE own_module = GetModuleHandleW(nullptr);
    const MappedDll plugin(L"small_frame_plugin.dll");
    symbolizer_.add_scan(
        scan_of(path_of(own_module), 1, offset_in(own_module, const_cast<void*>(return_address))));
    symbolizer_.add_scan(scan_of(plugin.path(), 2, plugin.offset_of("call_back") + 1));
    // Each lookup has to replace the module that the one before it loaded.
    for (int round = 0; round < 2; ++round) {
        EXPECT_NE(resolve(1).text.find("call_on_known_line"), std::string::npos) << resolve(1).text;
        EXPECT_NE(resolve(2).text.find("call_back"), std::string::npos) << resolve(2).text;
    }
}

TEST_F(SymbolizerTest, LoadsNoSymbolsOfALibrary) {
    const MappedDll library(L"mlt.dll");
    const std::uint64_t offset = library.offset_of("mlt_report") + 1;
    symbolizer_.add_scan(scan_of(library.path(), 1, offset));
    char expected[32];
    sprintf_s(expected, "mlt.dll+0x%llx", static_cast<unsigned long long>(offset));
    EXPECT_EQ(resolve(1).text, expected);
    EXPECT_TRUE(resolve(1).is_library);
}
