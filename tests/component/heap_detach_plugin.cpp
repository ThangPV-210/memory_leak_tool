#include <windows.h>

#include <iterator>

namespace {

HANDLE heap = nullptr;

}  // namespace

extern "C" __declspec(dllexport) void plugin_create_heap() {
    heap = HeapCreate(0, 0, 0);
    HeapAlloc(heap, 0, 32);
}

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, void* reserved) {
    // Set only when the process exits, with every other thread already killed.
    if (reason == DLL_PROCESS_DETACH && reserved != nullptr && HeapDestroy(heap) != FALSE) {
        constexpr char message[] = "heap destroyed on detach\n";
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), message,
                  static_cast<DWORD>(std::size(message) - 1), &written, nullptr);
    }
    return TRUE;
}
