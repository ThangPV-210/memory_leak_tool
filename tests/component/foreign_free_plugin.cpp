#include <windows.h>

#include <cstdlib>

#include "replace_import.h"

namespace {

void (*real_free)(void*) = nullptr;

void foreign_free(void* block) { real_free(block); }

}  // namespace

extern "C" __declspec(dllexport) void plugin_use_heap() {
    void* volatile block = std::malloc(48);
    std::free(block);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        // Stands in for another tool that has replaced the import before mlt looks at it.
        real_free = reinterpret_cast<void (*)(void*)>(
            mlt::test::replace_import(instance, "free", reinterpret_cast<void*>(&foreign_free)));
    }
    return TRUE;
}
