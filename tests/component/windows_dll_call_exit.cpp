#include <windows.h>

#include <cstdlib>
#include <iterator>

#include "late_user.h"
#include "scenario.h"
#include "windows_plugin.h"

// Unlike the other plugins this one frees nothing when it detaches.
extern "C" __declspec(dllimport) void* owner_alloc(HANDLE heap, SIZE_T size);

namespace {

using RtlDestroyHeapFn = void*(NTAPI*)(void*);

constexpr std::size_t huge_size = std::size_t{1} << 62;

RtlDestroyHeapFn real_destroy = nullptr;
HANDLE resize_heap = nullptr;
HANDLE calls_started[2] = {};
HANDLE calls_finished[2] = {};

void* NTAPI destroy_past_gate(void* heap) {
    SetEvent(calls_started[0]);
    WaitForSingleObject(gate_closed, INFINITE);
    return real_destroy(heap);
}

// Runs inside the HeapReAlloc that raised.
LONG CALLBACK wait_for_gate_in_realloc(EXCEPTION_POINTERS* exception) {
    if (exception->ExceptionRecord->ExceptionCode == STATUS_NO_MEMORY) {
        SetEvent(calls_started[1]);
        WaitForSingleObject(gate_closed, INFINITE);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

DWORD WINAPI destroy_heap(void* heap) {
    windows_heap_destroy(heap);
    SetEvent(calls_finished[0]);
    return 0;
}

DWORD WINAPI resize_block(void* block) {
    bool raised = false;
    __try {
        windows_heap_realloc(resize_heap, HEAP_GENERATE_EXCEPTIONS, block, huge_size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        raised = true;
    }
    mlt::test::check(raised, "HeapReAlloc raises");
    SetEvent(calls_finished[1]);
    return 0;
}

}  // namespace

void run_on_other_thread() {
    WaitForMultipleObjects(static_cast<DWORD>(std::size(calls_finished)), calls_finished, TRUE,
                           INFINITE);
}
void run_on_exiting_thread() {}

// The exit gate closes with one thread inside HeapDestroy and one inside HeapReAlloc.
int main() {
    mlt::test::keep(std::malloc(40));
    real_destroy = reinterpret_cast<RtlDestroyHeapFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDestroyHeap"));
    windows_replace_rtl_destroy_heap(reinterpret_cast<void*>(&destroy_past_gate));
    AddVectoredExceptionHandler(1, &wait_for_gate_in_realloc);
    for (int index = 0; index < 2; ++index) {
        calls_started[index] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        calls_finished[index] = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }
    start_late_thread();
    const HANDLE heap = HeapCreate(0, 0, 0);
    mlt::test::keep(owner_alloc(heap, 88));
    resize_heap = HeapCreate(0, 0, 0);
    CreateThread(nullptr, 0, &destroy_heap, heap, 0, nullptr);
    CreateThread(nullptr, 0, &resize_block, HeapAlloc(resize_heap, 0, 89), 0, nullptr);
    WaitForMultipleObjects(static_cast<DWORD>(std::size(calls_started)), calls_started, TRUE,
                           INFINITE);
    return mlt::test::finish();
}
