#include <windows.h>

#include <mlt/mlt.h>

// A program for mlt_watch whose only growing leaks are in a /MT DLL that loads while it runs.
int main() {
    constexpr ULONGLONG duration_ms = 3000;
    constexpr DWORD pause_ms = 10;
    mlt_version();
    const HMODULE plugin = LoadLibraryW(L"late_static_plugin.dll");
    const auto leak = reinterpret_cast<void (*)()>(GetProcAddress(plugin, "plugin_leak"));
    if (leak == nullptr) {
        return 1;
    }
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < duration_ms) {
        leak();
        Sleep(pause_ms);
    }
    return 0;
}
