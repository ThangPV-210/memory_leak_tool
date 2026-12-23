#include <windows.h>

#include "scenario.h"
#include "windows_plugin.h"

namespace {

using RtlDestroyHeapFn = void*(NTAPI*)(void*);

constexpr DWORD raised_code = 0xE0000001;

RtlDestroyHeapFn real_destroy = nullptr;
bool should_raise = false;

void* NTAPI raise_or_destroy(void* heap) {
    if (should_raise) {
        RaiseException(raised_code, 0, 0, nullptr);
    }
    return real_destroy(heap);
}

DWORD catch_destroy(HANDLE heap) {
    __try {
        windows_heap_destroy(heap);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    return 0;
}

}  // namespace

// The heap outlives the first HeapDestroy, so the second one must still drop its records.
int main() {
    real_destroy = reinterpret_cast<RtlDestroyHeapFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDestroyHeap"));
    windows_replace_rtl_destroy_heap(reinterpret_cast<void*>(&raise_or_destroy));
    const HANDLE heap = HeapCreate(0, 0, 0);
    mlt::test::keep(HeapAlloc(heap, 0, 72));
    should_raise = true;
    mlt::test::check(catch_destroy(heap) == raised_code, "the program gets the exception");
    should_raise = false;
    mlt::test::check(windows_heap_destroy(heap) != FALSE, "the second HeapDestroy");
    mlt_report();
    return mlt::test::finish();
}
