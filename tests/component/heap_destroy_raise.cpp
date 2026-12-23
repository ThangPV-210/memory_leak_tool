#include <windows.h>

#include <cstdlib>
#include <string_view>

#include "scenario.h"
#include "windows_plugin.h"

namespace {

using HeapDestroyFn = BOOL(WINAPI*)(HANDLE);
using RtlDestroyHeapFn = void*(NTAPI*)(void*);

constexpr DWORD longest_wait_ms = 5000;

DWORD catch_destroy(HeapDestroyFn destroy, HANDLE heap) {
    __try {
        destroy(heap);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    return 0;
}

DWORD WINAPI destroy_heap(void* heap) { return HeapDestroy(heap) != FALSE ? 1 : 0; }

}  // namespace

// The argument tells which handle HeapDestroy gets: garbage, dead, or unseen when mlt missed its
// end. A second argument makes the call come from a Windows DLL.
int main(int argument_count, char** arguments) {
    const std::string_view kind = argument_count > 1 ? arguments[1] : "garbage";
    const HeapDestroyFn hooked_destroy = argument_count > 2 ? &windows_heap_destroy : &HeapDestroy;
    const auto system_destroy = reinterpret_cast<HeapDestroyFn>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "HeapDestroy"));
    // mlt also hooks the imports of kernel32 and kernelbase.
    const auto unseen_destroy = reinterpret_cast<RtlDestroyHeapFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDestroyHeap"));
    const HANDLE other_heap = HeapCreate(0, 0, 0);
    mlt::test::keep(HeapAlloc(other_heap, 0, 24));
    HANDLE heap = VirtualAlloc(nullptr, 1, MEM_RESERVE, PAGE_NOACCESS);
    if (kind != "garbage") {
        heap = HeapCreate(0, 0, 0);
        mlt::test::keep(HeapAlloc(heap, 0, 32));
        const bool destroyed =
            kind == "dead" ? HeapDestroy(heap) != FALSE : unseen_destroy(heap) == nullptr;
        mlt::test::check(destroyed, "the first HeapDestroy");
    }

    const DWORD expected_code = catch_destroy(system_destroy, heap);
    mlt::test::check(expected_code != 0, "Windows raises an exception");
    mlt::test::check(catch_destroy(hooked_destroy, heap) == expected_code,
                     "the program gets the same exception");

    // Both only work when the hook let go of the thread and of its lock.
    mlt::test::keep(std::malloc(40));
    const HANDLE thread = CreateThread(nullptr, 0, &destroy_heap, other_heap, 0, nullptr);
    mlt::test::check(WaitForSingleObject(thread, longest_wait_ms) == WAIT_OBJECT_0,
                     "another thread can destroy a heap");
    mlt_report();
    return mlt::test::finish();
}
