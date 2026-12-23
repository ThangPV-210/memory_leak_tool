#include <windows.h>

#include "scenario.h"

extern "C" {
__declspec(dllimport) void* NTAPI RtlAllocateHeap(void* heap, ULONG flags, SIZE_T size);
__declspec(dllimport) void* NTAPI RtlReAllocateHeap(void* heap, ULONG flags, void* block,
                                                    SIZE_T size);
__declspec(dllimport) BOOLEAN NTAPI RtlFreeHeap(void* heap, ULONG flags, void* block);
__declspec(dllimport) void* NTAPI RtlDestroyHeap(void* heap);
}

// HeapAlloc is a forward to RtlAllocateHeap, so direct imports of ntdll need every hook too.
int main() {
    const HANDLE heap = HeapCreate(0, 0, 0);
    mlt::test::keep(RtlAllocateHeap(GetProcessHeap(), 0, 24));
    void* const block = RtlReAllocateHeap(heap, 0, RtlAllocateHeap(heap, 0, 40), 5000);
    mlt::test::check(RtlFreeHeap(heap, 0, block) != FALSE, "RtlFreeHeap");
    mlt::test::keep(RtlAllocateHeap(heap, 0, 48));
    // Unlike HeapDestroy, null means success.
    mlt::test::check(RtlDestroyHeap(GetProcessHeap()) != nullptr, "the process heap stays");
    mlt::test::check(RtlDestroyHeap(heap) == nullptr, "RtlDestroyHeap");
    mlt_report();
    return mlt::test::finish();
}
