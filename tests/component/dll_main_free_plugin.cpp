#include <windows.h>

#include <cstdlib>

namespace {

void* volatile kept_block = nullptr;
// Never freed: a real leak inside the DLL.
void* volatile leaked_block = nullptr;

}  // namespace

extern "C" __declspec(dllexport) void plugin_keep_block() { kept_block = std::malloc(48); }

extern "C" __declspec(dllexport) void plugin_leak_block() { leaked_block = std::malloc(40); }

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    // Before the CRT of the DLL runs its destructors.
    if (reason == DLL_PROCESS_DETACH) {
        std::free(kept_block);
    }
    return TRUE;
}
