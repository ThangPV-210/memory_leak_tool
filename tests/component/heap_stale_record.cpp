#include <windows.h>

#include "scenario.h"

namespace {

using HeapAllocFn = void*(WINAPI*)(HANDLE, DWORD, SIZE_T);
using RtlFreeHeapFn = BOOLEAN(NTAPI*)(HANDLE, DWORD, void*);

template <class Function>
Function unhooked(const wchar_t* module, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(module), name));
}

// Big enough for its own pages, which another heap can get once the block is freed.
constexpr SIZE_T block_size = SIZE_T{4} << 20;

}  // namespace

// mlt sees neither the free on the first heap nor the new block on the second one.
int main() {
    const auto unseen_alloc = unhooked<HeapAllocFn>(L"kernel32.dll", "HeapAlloc");
    // mlt also hooks the imports of kernel32 and kernelbase.
    const auto unseen_free = unhooked<RtlFreeHeapFn>(L"ntdll.dll", "RtlFreeHeap");
    const HANDLE other_heap = HeapCreate(0, 0, 0);
    int reused_count = 0;
    for (int round = 0; round < 1000 && reused_count < 5; ++round) {
        const HANDLE heap = HeapCreate(0, 0, 0);
        void* const stale = HeapAlloc(heap, 0, block_size);
        unseen_free(heap, 0, stale);
        void* const block = unseen_alloc(other_heap, 0, block_size);
        if (block == stale) {
            ++reused_count;
            mlt::test::check(HeapFree(other_heap, 0, block) != FALSE, "HeapFree of a valid block");
            continue;
        }
        unseen_free(other_heap, 0, block);
        // Drops the stale record of this round.
        HeapDestroy(heap);
    }
    mlt::test::check(reused_count == 5, "another heap got the address");
    mlt_report();
    return mlt::test::finish();
}
