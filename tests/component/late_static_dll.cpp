#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "scenario.h"

namespace {

constexpr int cycle_count = 3000;
constexpr int report_count = 10;

wchar_t static_name[] = L"late_static_plugin.dll";
wchar_t shared_name[] = L"late_shared_plugin.dll";
wchar_t no_pdb_name[] = L"late_no_pdb_plugin.dll";
std::atomic<bool> stopping{false};

HMODULE load_and_call(const wchar_t* dll_name, const char* function_name) {
    const HMODULE plugin = LoadLibraryW(dll_name);
    const auto function = reinterpret_cast<void (*)()>(GetProcAddress(plugin, function_name));
    mlt::test::check(function != nullptr, function_name);
    if (function != nullptr) {
        function();
    }
    return plugin;
}

void replace(const wchar_t* first_name, const wchar_t* second_name) {
    const HMODULE first = load_and_call(first_name, "plugin_leak");
    mlt_report();
    FreeLibrary(first);
    const HMODULE second = load_and_call(second_name, "plugin_leak");
    mlt::test::check(second == first, "both DLLs load at the same address");
}

DWORD WINAPI load_and_unload(void* dll_name) {
    while (!stopping) {
        FreeLibrary(load_and_call(static_cast<const wchar_t*>(dll_name), "plugin_use"));
    }
    return 0;
}

void use_threads() {
    HANDLE threads[4];
    for (std::size_t index = 0; index < std::size(threads); ++index) {
        threads[index] = CreateThread(nullptr, 0, &load_and_unload,
                                      index % 2 == 0 ? static_name : shared_name, 0, nullptr);
    }
    for (int index = 0; index < report_count; ++index) {
        mlt_report();
    }
    stopping = true;
    WaitForMultipleObjects(static_cast<DWORD>(std::size(threads)), threads, TRUE, INFINITE);
}

// The plugin shares its address with an earlier DLL, so a swap elsewhere drops its symbols too.
void swap_elsewhere() {
    FreeLibrary(LoadLibraryW(shared_name));
    load_and_call(static_name, "plugin_leak");
    FreeLibrary(LoadLibraryW(L"first_version_plugin.dll"));
    mlt_report();
    FreeLibrary(LoadLibraryW(L"second_version_plugin.dll"));
    mlt_report();
}

}  // namespace

// Usage: unload, static_first, shared_first, no_pdb_second, swap_elsewhere, cycle or threads.
int main(int argument_count, char** arguments) {
    const char* const mode = argument_count > 1 ? arguments[1] : "";
    mlt_version();
    if (std::strcmp(mode, "unload") == 0) {
        FreeLibrary(load_and_call(static_name, "plugin_leak"));
    } else if (std::strcmp(mode, "static_first") == 0) {
        replace(static_name, shared_name);
    } else if (std::strcmp(mode, "shared_first") == 0) {
        replace(shared_name, static_name);
    } else if (std::strcmp(mode, "no_pdb_second") == 0) {
        replace(static_name, no_pdb_name);
    } else if (std::strcmp(mode, "swap_elsewhere") == 0) {
        swap_elsewhere();
    } else if (std::strcmp(mode, "cycle") == 0) {
        for (int index = 0; index < cycle_count; ++index) {
            FreeLibrary(load_and_call(static_name, "plugin_use"));
        }
        mlt::test::check(GetModuleHandleW(static_name) == nullptr, "plugin unloads");
    } else if (std::strcmp(mode, "threads") == 0) {
        use_threads();
    } else {
        mlt::test::check(false, "unknown mode");
    }
    return mlt::test::finish();
}
