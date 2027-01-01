#include <windows.h>

#include <cstdio>

#include "wrong_delete.h"

#ifndef PLUGIN_NAME
#define PLUGIN_NAME L"unload_plugin.dll"
#endif

// Plugin host: loads mlt at runtime under ACG, so scenario.h (which imports mlt) is not used.
namespace {

int failure_count = 0;

void check(bool passed, const char* what) {
    if (!passed) {
        std::fprintf(stderr, "SCENARIO FAIL: %s\n", what);
        ++failure_count;
    }
}

const IMAGE_DATA_DIRECTORY& iat_directory(const unsigned char* base) {
    const auto* dos_header = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt_headers =
        reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos_header->e_lfanew);
    return nt_headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT];
}

// Under ACG an executable page can never become writable, so patching this IAT fails.
bool make_iat_executable(HMODULE module) {
    auto* const base = reinterpret_cast<unsigned char*>(module);
    const IMAGE_DATA_DIRECTORY& iat = iat_directory(base);
    DWORD old_protect = 0;
    return iat.VirtualAddress != 0 &&
           VirtualProtect(base + iat.VirtualAddress, iat.Size, PAGE_EXECUTE_READ, &old_protect);
}

bool enable_acg() {
    PROCESS_MITIGATION_DYNAMIC_CODE_POLICY policy{};
    policy.ProhibitDynamicCode = 1;
    return SetProcessMitigationPolicy(ProcessDynamicCodePolicy, &policy, sizeof(policy)) != FALSE;
}

bool iat_points_into(HMODULE module, HMODULE target) {
    auto* const base = reinterpret_cast<unsigned char*>(module);
    const IMAGE_DATA_DIRECTORY& iat = iat_directory(base);
    auto* const slots = reinterpret_cast<void**>(base + iat.VirtualAddress);
    const DWORD flags =
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    for (std::size_t index = 0; index < iat.Size / sizeof(void*); ++index) {
        HMODULE owner = nullptr;
        if (slots[index] != nullptr &&
            GetModuleHandleExW(flags, static_cast<LPCWSTR>(slots[index]), &owner) &&
            owner == target) {
            return true;
        }
    }
    return false;
}

}  // namespace

// Any argument loads the plugin after mlt.dll, with an IAT that ACG leaves patchable.
int main(int argument_count, char**) {
    const bool loads_plugin_late = argument_count > 1;
    if (loads_plugin_late) {
        LoadLibraryW(L"mlt.dll");
        check(enable_acg(), "ACG enabled");
    }
    const HMODULE plugin = LoadLibraryW(PLUGIN_NAME);
    check(plugin != nullptr, "plugin load");
    if (plugin == nullptr) {
        return 1;
    }
    if (!loads_plugin_late) {
        check(make_iat_executable(plugin), "plugin IAT made executable");
        check(enable_acg(), "ACG enabled");
    }
    const HMODULE mlt = LoadLibraryW(L"mlt.dll");
    check(mlt != nullptr, "mlt.dll load");
    if (mlt == nullptr) {
        return 1;
    }
    check(iat_points_into(plugin, mlt) == loads_plugin_late,
          "only a skipped plugin keeps the raw CRT");

    using PluginFn = void (*)();
    const auto plugin_alloc_and_free =
        reinterpret_cast<PluginFn>(GetProcAddress(plugin, "plugin_alloc_and_free"));
    check(plugin_alloc_and_free != nullptr, "plugin export found");
    if (plugin_alloc_and_free != nullptr) {
        plugin_alloc_and_free();
    }
    const auto plugin_leak = reinterpret_cast<PluginFn>(GetProcAddress(plugin, "plugin_leak"));
    check(plugin_leak != nullptr, "plugin leak found");
    if (plugin_leak != nullptr) {
        plugin_leak();
    }
#ifdef EXE_LEAK
    // The report has no symbols, so a static CRT of the exe could own this block as well.
    static void* volatile kept_block = std::malloc(24);
    check(kept_block != nullptr, "exe block");
#endif
    // A skipped plugin may free blocks unseen, so this mismatch is no longer certain.
    check(mlt::test::free_new_as_array(mlt), "new layer exports found");

    if (failure_count == 0) {
        std::fprintf(stderr, "SCENARIO OK\n");
    }
    return failure_count == 0 ? 0 : 1;
}
