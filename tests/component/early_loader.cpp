#include <windows.h>

namespace {

HMODULE plugin = nullptr;

}  // namespace

extern "C" __declspec(dllexport) HMODULE early_plugin() { return plugin; }

// Loads the plugin before mlt.dll starts, so mlt finds it among the loaded modules.
BOOL WINAPI DllMain(HINSTANCE, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        plugin = LoadLibraryW(L"silent_unload_plugin.dll");
    }
    return TRUE;
}
