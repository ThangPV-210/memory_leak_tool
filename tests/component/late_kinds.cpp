#include <windows.h>

#include "scenario.h"

namespace {

template <class Function>
Function find_late_export(const wchar_t* dll, const char* name) {
    mlt::test::check(GetModuleHandleW(dll) == nullptr, "the DLL is not loaded yet");
    const auto function = reinterpret_cast<Function>(GetProcAddress(LoadLibraryW(dll), name));
    mlt::test::check(function != nullptr, name);
    return function;
}

}  // namespace

// Late DLLs that differ from this program: another CRT, a static CRT, and one of Windows.
int main() {
    mlt_version();
    if (const auto leak =
            find_late_export<void (*)()>(L"other_crt_plugin.dll", "dependency_leak")) {
        leak();
    }
    if (const auto leak =
            find_late_export<void* (*)()>(L"static_crt_leak_plugin.dll", "static_crt_leak")) {
        mlt::test::keep(leak());
    }
    // FreeMibTable gives a block back to the process heap.
    void* const block = HeapAlloc(GetProcessHeap(), 0, 24);
    if (const auto release =
            find_late_export<void(WINAPI*)(void*)>(L"iphlpapi.dll", "FreeMibTable")) {
        release(block);
    }
    // WTSFreeMemory calls LocalFree.
    void* const local_block = HeapAlloc(GetProcessHeap(), 0, 28);
    if (const auto release =
            find_late_export<void(WINAPI*)(void*)>(L"wtsapi32.dll", "WTSFreeMemory")) {
        release(local_block);
    }
    LocalFree(HeapAlloc(GetProcessHeap(), 0, 30));
    mlt_report();
    return mlt::test::finish();
}
