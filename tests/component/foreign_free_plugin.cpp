#include <windows.h>

#include <cstdlib>
#include <cstring>

namespace {

void (*real_free)(void*) = nullptr;

void foreign_free(void* block) { real_free(block); }

// Stands in for another tool that has replaced the import before mlt looks at it.
void replace_free(HMODULE module) {
    auto* const base = reinterpret_cast<unsigned char*>(module);
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD imports =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    for (auto* library = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports);
         library->Name != 0; ++library) {
        const auto* names =
            reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + library->OriginalFirstThunk);
        auto* slot = reinterpret_cast<void**>(base + library->FirstThunk);
        for (; names->u1.AddressOfData != 0; ++names, ++slot) {
            const auto* const import =
                reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal) ||
                std::strcmp(import->Name, "free") != 0) {
                continue;
            }
            real_free = reinterpret_cast<void (*)(void*)>(*slot);
            DWORD old_protect = 0;
            VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_protect);
            *slot = reinterpret_cast<void*>(&foreign_free);
            VirtualProtect(slot, sizeof(void*), old_protect, &old_protect);
        }
    }
}

}  // namespace

extern "C" __declspec(dllexport) void plugin_use_heap() {
    void* volatile block = std::malloc(48);
    std::free(block);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        replace_free(instance);
    }
    return TRUE;
}
