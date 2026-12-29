#include <windows.h>

#include <cstdlib>

extern "C" __declspec(dllimport) void dependency_leak();

namespace {

void* volatile kept_block = nullptr;

struct GlobalLeak {
    GlobalLeak() { kept_block = std::malloc(101); }
};
GlobalLeak global_leak;

}  // namespace

extern "C" __declspec(dllexport) void plugin_leak() {
    kept_block = std::malloc(103);
    kept_block = HeapAlloc(GetProcessHeap(), 0, 104);
    dependency_leak();
}

extern "C" __declspec(dllexport) void plugin_free(void* block) { std::free(block); }

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        kept_block = std::malloc(102);
    }
    return TRUE;
}
