#include <windows.h>

#include <cstddef>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_create_heap();

namespace {

using DestroyFn = void*(NTAPI*)(void*);

HANDLE destroy_entered = nullptr;
HANDLE stuck_heap = nullptr;
DestroyFn real_destroy = nullptr;

void* NTAPI stay_in_destroy(void* heap) {
    if (heap == stuck_heap) {
        SetEvent(destroy_entered);
        Sleep(INFINITE);
    }
    return real_destroy(heap);
}

// HeapDestroy in kernelbase.dll ends in a call through this import.
bool replace_rtl_destroy_heap() {
    auto* const base = reinterpret_cast<unsigned char*>(GetModuleHandleW(L"kernelbase.dll"));
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& table =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT];
    auto* const slots = reinterpret_cast<void**>(base + table.VirtualAddress);
    real_destroy = reinterpret_cast<DestroyFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDestroyHeap"));
    for (std::size_t index = 0; index < table.Size / sizeof(void*); ++index) {
        DWORD old_protect = 0;
        if (slots[index] == reinterpret_cast<void*>(real_destroy) &&
            VirtualProtect(&slots[index], sizeof(void*), PAGE_READWRITE, &old_protect)) {
            slots[index] = reinterpret_cast<void*>(&stay_in_destroy);
            VirtualProtect(&slots[index], sizeof(void*), old_protect, &old_protect);
            return true;
        }
    }
    return false;
}

DWORD WINAPI destroy_heap(void* heap) { return HeapDestroy(heap) != FALSE ? 1 : 0; }

}  // namespace

// The exit kills a thread inside HeapDestroy, then a DLL destroys its heap on detach.
int main() {
    plugin_create_heap();
    destroy_entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    stuck_heap = HeapCreate(0, 0, 0);
    mlt::test::keep(HeapAlloc(stuck_heap, 0, 24));
    mlt::test::check(replace_rtl_destroy_heap(), "the import of kernelbase.dll is replaced");
    CreateThread(nullptr, 0, &destroy_heap, stuck_heap, 0, nullptr);
    WaitForSingleObject(destroy_entered, INFINITE);
    ExitProcess(mlt::test::finish());
}
