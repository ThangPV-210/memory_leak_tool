#include <windows.h>

#include <cstdlib>

#include "scenario.h"

namespace {

HMODULE plugin = nullptr;

void load(const wchar_t* path) {
    const HMODULE replaced = plugin;
    if (replaced != nullptr) {
        FreeLibrary(replaced);
    }
    plugin = LoadLibraryW(path);
    mlt::test::check(plugin != nullptr, "the plugin loads");
    mlt::test::check(replaced == nullptr || plugin == replaced, "the plugins share an address");
}

void leak(const char* name) {
    mlt::test::keep(reinterpret_cast<void* (*)()>(GetProcAddress(plugin, name))());
}

// DbgHelp may load no PDB by now, so exit must have loaded the one of the plugin.
void leak_late() { leak("plugin_leak_late"); }

}  // namespace

// The report caches the plugin's frame. DbgHelp then forgets the plugin, as another DLL had its
// address in between.
int main() {
    mlt_version();
    load(L"second_version_plugin.dll");
    leak("plugin_leak");
    mlt_report();
    load(L"first_version_plugin.dll");
    load(L"second_version_plugin.dll");
    std::atexit(&leak_late);
    return mlt::test::finish();
}
