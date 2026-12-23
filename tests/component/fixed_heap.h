#pragma once

#include <windows.h>

#include "scenario.h"

// Memory that heaps are created in one after another, so each has the address of the last one.
class FixedHeapMemory {
public:
    HANDLE create_heap() {
        using RtlCreateHeapFn = HANDLE(NTAPI*)(ULONG, void*, SIZE_T, SIZE_T, void*, void*);
        const auto create = reinterpret_cast<RtlCreateHeapFn>(
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlCreateHeap"));
        if (memory_ != nullptr) {
            // Windows wants zeroed pages.
            VirtualFree(memory_, size, MEM_DECOMMIT);
        }
        memory_ =
            VirtualAlloc(memory_, size, memory_ == nullptr ? MEM_RESERVE | MEM_COMMIT : MEM_COMMIT,
                         PAGE_READWRITE);
        const HANDLE heap = create(0, memory_, size, size, nullptr, nullptr);
        mlt::test::check(heap != nullptr && heap == memory_,
                         "the heap starts at the given address");
        return heap;
    }

private:
    static constexpr SIZE_T size = SIZE_T{1} << 20;

    void* memory_ = nullptr;
};
