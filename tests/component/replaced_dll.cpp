#include <windows.h>

#include <cwchar>
#include <iterator>

#include "scenario.h"

namespace {

void enter_exe_folder() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    *std::wcsrchr(path, L'\\') = L'\0';
    SetCurrentDirectoryW(path);
}

HMODULE load_version(const wchar_t* version_path) {
    mlt::test::check(CopyFileW(version_path, L"replaced_plugin.dll", FALSE), "the file is written");
    const HMODULE plugin = LoadLibraryW(L"replaced_plugin.dll");
    mlt::test::check(plugin != nullptr, "the plugin loads");
    if (plugin != nullptr) {
        mlt::test::keep(reinterpret_cast<void* (*)()>(GetProcAddress(plugin, "plugin_leak"))());
    }
    return plugin;
}

}  // namespace

// Another build of a DLL takes over the path and the address of the first one.
int main() {
    mlt_version();
    enter_exe_folder();
    const HMODULE first_version = load_version(L"first_version_plugin.dll");
    mlt_report();
    FreeLibrary(first_version);
    const HMODULE second_version = load_version(L"second_version_plugin.dll");
    mlt::test::check(second_version == first_version, "both versions load at the same address");
    return mlt::test::finish();
}
