#include <windows.h>

#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_keep_block();

namespace {

using HeapAllocFn = void*(WINAPI*)(HANDLE, DWORD, SIZE_T);
using HeapReAllocFn = void*(WINAPI*)(HANDLE, DWORD, void*, SIZE_T);

constexpr SIZE_T huge_size = SIZE_T{1} << 62;

struct Raised {
    DWORD code;
    DWORD flags;
    DWORD parameter_count;
    void* address;
};

int copy_exception(const EXCEPTION_POINTERS* pointers, Raised& raised) {
    const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
    raised = {record.ExceptionCode, record.ExceptionFlags, record.NumberParameters,
              record.ExceptionAddress};
    return EXCEPTION_EXECUTE_HANDLER;
}

Raised catch_alloc(HeapAllocFn allocate, HANDLE heap, DWORD flags) {
    Raised raised{};
    __try {
        mlt::test::keep(allocate(heap, flags, huge_size));
    } __except (copy_exception(GetExceptionInformation(), raised)) {
    }
    return raised;
}

Raised catch_realloc(HeapReAllocFn reallocate, HANDLE heap, DWORD flags, void* block) {
    Raised raised{};
    __try {
        mlt::test::keep(reallocate(heap, flags, block, huge_size));
    } __except (copy_exception(GetExceptionInformation(), raised)) {
    }
    return raised;
}

template <class Function>
Function unhooked(const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), name));
}

void check_same(const Raised& hooked, const Raised& expected, const char* what) {
    mlt::test::check(expected.code == STATUS_NO_MEMORY, "Windows raises STATUS_NO_MEMORY");
    mlt::test::check(hooked.code == expected.code && hooked.flags == expected.flags &&
                         hooked.parameter_count == expected.parameter_count &&
                         hooked.address == expected.address,
                     what);
}

}  // namespace

// The plugin makes the exit report close the exit gate, which waits for calls still in a hook.
int main() {
    plugin_keep_block();
    const HANDLE raising_heap = HeapCreate(HEAP_GENERATE_EXCEPTIONS, 0, 0);
    const auto real_alloc = unhooked<HeapAllocFn>("HeapAlloc");
    const auto real_realloc = unhooked<HeapReAllocFn>("HeapReAlloc");

    check_same(catch_alloc(&HeapAlloc, GetProcessHeap(), HEAP_GENERATE_EXCEPTIONS),
               catch_alloc(real_alloc, GetProcessHeap(), HEAP_GENERATE_EXCEPTIONS),
               "HeapAlloc raises the same with the flag");
    check_same(catch_alloc(&HeapAlloc, raising_heap, 0), catch_alloc(real_alloc, raising_heap, 0),
               "HeapAlloc raises the same on a raising heap");
    // Only tracked when the hooks above let go of the thread.
    mlt::test::keep(std::malloc(24));

    void* const block = HeapAlloc(raising_heap, 0, 40);
    check_same(catch_realloc(&HeapReAlloc, raising_heap, 0, block),
               catch_realloc(real_realloc, raising_heap, 0, block), "HeapReAlloc raises the same");
    mlt::test::keep(std::malloc(56));
    return mlt::test::finish();
}
