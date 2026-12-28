#include <windows.h>

#include <cstdlib>
#include <initializer_list>
#include <string_view>

#include "replace_import.h"
#include "scenario.h"

namespace {

HMODULE plugin = nullptr;
bool should_swap = false;

DWORD WINAPI swap_plugins(void*) {
    for (const wchar_t* const version :
         {L"first_version_plugin.dll", L"second_version_plugin.dll"}) {
        const HMODULE replaced = plugin;
        FreeLibrary(replaced);
        plugin = LoadLibraryW(version);
        mlt::test::check(plugin == replaced, "both plugins load at the same address");
    }
    return 0;
}

// mlt converts each name that DbgHelp returns, so this runs in the middle of a report. It also
// converts the path of each DLL that loads, but then this thread holds the loader lock.
int WINAPI convert_and_swap(UINT code_page, DWORD flags, const wchar_t* text, int length, char* out,
                            int capacity, const char* fallback, BOOL* used_fallback) {
    if (should_swap &&
        std::wstring_view(text, length).find(L"leak_large") != std::wstring_view::npos) {
        should_swap = false;
        const HANDLE thread = CreateThread(nullptr, 0, &swap_plugins, nullptr, 0, nullptr);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    return WideCharToMultiByte(code_page, flags, text, length, out, capacity, fallback,
                               used_fallback);
}

void* volatile large_block = nullptr;
void* volatile plugin_block = nullptr;

// Not inlined, so each has its own line in Release too.
__declspec(noinline) void leak_small() { mlt::test::keep(std::malloc(32)); }

__declspec(noinline) void leak_large() { large_block = std::malloc(42); }

}  // namespace

int main() {
    mlt_version();
    plugin = LoadLibraryW(L"second_version_plugin.dll");
    mlt::test::check(plugin != nullptr, "the plugin loads");
    mlt::test::check(
        mlt::test::replace_import(GetModuleHandleW(L"mlt.dll"), "WideCharToMultiByte",
                                  reinterpret_cast<void*>(&convert_and_swap)) != nullptr,
        "mlt converts names");
    leak_small();
    leak_large();
    // Its frames come after those of the largest leak, so after the swap.
    plugin_block = reinterpret_cast<void* (*)()>(GetProcAddress(plugin, "plugin_leak"))();
    should_swap = true;
    mlt_report();
    mlt::test::check(!should_swap, "the swap ran");
    std::fprintf(stderr, "swapped\n");
    mlt_report();
    return mlt::test::finish();
}
