#include <windows.h>

#include <cstddef>
#include <cstring>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_create_heap();

namespace {

using DestroyFn = void*(NTAPI*)(void*);

HANDLE destroy_entered = nullptr;
HANDLE stuck_heap = nullptr;
DestroyFn next_destroy = nullptr;

void* NTAPI stay_in_destroy(void* heap) {
    if (heap == stuck_heap) {
        SetEvent(destroy_entered);
        Sleep(INFINITE);
    }
    return next_destroy(heap);
}

// HeapDestroy in kernelbase.dll ends in a call through this import, which may hold mlt's hook.
bool replace_rtl_destroy_heap() {
    auto* const base = reinterpret_cast<unsigned char*>(GetModuleHandleW(L"kernelbase.dll"));
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto* descriptor = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(
        base + headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; descriptor->Name != 0; ++descriptor) {
        const auto* const names =
            reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + descriptor->OriginalFirstThunk);
        auto* const slots = reinterpret_cast<void**>(base + descriptor->FirstThunk);
        for (std::size_t index = 0; names[index].u1.AddressOfData != 0; ++index) {
            const ULONGLONG name = names[index].u1.AddressOfData;
            DWORD old_protect = 0;
            if (!IMAGE_SNAP_BY_ORDINAL64(name) &&
                std::strcmp(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + name)->Name,
                            "RtlDestroyHeap") == 0 &&
                VirtualProtect(&slots[index], sizeof(void*), PAGE_READWRITE, &old_protect)) {
                next_destroy = reinterpret_cast<DestroyFn>(slots[index]);
                slots[index] = reinterpret_cast<void*>(&stay_in_destroy);
                VirtualProtect(&slots[index], sizeof(void*), old_protect, &old_protect);
                return true;
            }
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
    if (!replace_rtl_destroy_heap()) {
        mlt::test::check(false, "the import of kernelbase.dll is replaced");
        return mlt::test::finish();
    }
    CreateThread(nullptr, 0, &destroy_heap, stuck_heap, 0, nullptr);
    WaitForSingleObject(destroy_entered, INFINITE);
    ExitProcess(mlt::test::finish());
}
