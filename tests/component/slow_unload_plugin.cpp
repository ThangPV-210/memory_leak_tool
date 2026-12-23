#include <windows.h>

#include <cstdlib>

namespace {

// Long enough for the reporter to get stuck on the loader lock inside DbgHelp.
constexpr DWORD unload_ms = 500;

struct SlowUnload {
    HANDLE started = nullptr;
    ~SlowUnload() {
        if (started != nullptr) {
            SetEvent(started);
            Sleep(unload_ms);
        }
    }
};

SlowUnload slow_unload;
// Never freed: a real leak inside the DLL.
void* volatile leaked_block = nullptr;

}  // namespace

extern "C" __declspec(dllexport) void plugin_signal_unload(HANDLE started) {
    slow_unload.started = started;
}

extern "C" __declspec(dllexport) void plugin_leak_block() { leaked_block = std::malloc(40); }
