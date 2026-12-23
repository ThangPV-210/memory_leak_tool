#include <windows.h>

#include "late_user.h"
#include "scenario.h"
#include "windows_plugin.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

using RtlDestroyHeapFn = void*(NTAPI*)(void*);

RtlDestroyHeapFn real_destroy = nullptr;
HANDLE destroy_started = nullptr;
HANDLE destroy_finished = nullptr;

void* NTAPI destroy_past_gate(void* heap) {
    SetEvent(destroy_started);
    WaitForSingleObject(gate_closed, INFINITE);
    return real_destroy(heap);
}

DWORD WINAPI destroy_heap(void* heap) {
    windows_heap_destroy(heap);
    SetEvent(destroy_finished);
    return 0;
}

}  // namespace

void run_on_other_thread() { WaitForSingleObject(destroy_finished, INFINITE); }
void run_on_exiting_thread() {}

// The exit gate closes with a thread inside HeapDestroy.
int main() {
    plugin_leak_block();
    real_destroy = reinterpret_cast<RtlDestroyHeapFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDestroyHeap"));
    windows_replace_rtl_destroy_heap(reinterpret_cast<void*>(&destroy_past_gate));
    destroy_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    destroy_finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    start_late_thread();
    const HANDLE heap = HeapCreate(0, 0, 0);
    mlt::test::keep(HeapAlloc(heap, 0, 88));
    CreateThread(nullptr, 0, &destroy_heap, heap, 0, nullptr);
    WaitForSingleObject(destroy_started, INFINITE);
    return mlt::test::finish();
}
