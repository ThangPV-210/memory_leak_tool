#include <windows.h>

#include <crtdbg.h>
#include <malloc.h>

#include <cstdlib>
#include <cstring>
#include <cwchar>

#define WINDOWS_PLUGIN_API extern "C" __declspec(dllexport)

namespace {

HMODULE self_module = nullptr;

// Tells mlt that this DLL lies below the Windows directory, without writing anything there.
DWORD WINAPI fake_module_file_name(HMODULE module, wchar_t* path, DWORD capacity) {
    if (module != self_module) {
        return GetModuleFileNameW(module, path, capacity);
    }
    wchar_t windows_dir[MAX_PATH];
    GetSystemWindowsDirectoryW(windows_dir, MAX_PATH);
    return static_cast<DWORD>(
        swprintf_s(path, capacity, L"%s\\System32\\windows_plugin.dll", windows_dir));
}

#ifdef LOCKED_IMPORTS
// Refuses to make the imports of this DLL writable.
BOOL WINAPI guarded_virtual_protect(void* address, SIZE_T size, DWORD protect, DWORD* old_protect) {
    const auto* const base = reinterpret_cast<const unsigned char*>(self_module);
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    if (address >= base && address < base + headers->OptionalHeader.SizeOfImage) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return VirtualProtect(address, size, protect, old_protect);
}
#endif

void replace_import(HMODULE module, const char* name, void* replacement) {
    auto* const base = reinterpret_cast<unsigned char*>(module);
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD imports =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    for (auto* library = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports);
         library->Name != 0; ++library) {
        auto* names =
            reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + library->OriginalFirstThunk);
        auto* slot = reinterpret_cast<void**>(base + library->FirstThunk);
        for (; names->u1.AddressOfData != 0; ++names, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) {
                continue;
            }
            const auto* const import =
                reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (std::strcmp(import->Name, name) == 0) {
                DWORD old_protect = 0;
                VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_protect);
                *slot = replacement;
                VirtualProtect(slot, sizeof(void*), old_protect, &old_protect);
            }
        }
    }
}

}  // namespace

WINDOWS_PLUGIN_API void* windows_malloc(std::size_t size) { return std::malloc(size); }
WINDOWS_PLUGIN_API void windows_free(void* block) { std::free(block); }
WINDOWS_PLUGIN_API void windows_aligned_free(void* block) { _aligned_free(block); }
WINDOWS_PLUGIN_API void windows_free_dbg(void* block) { _free_dbg(block, _NORMAL_BLOCK); }
WINDOWS_PLUGIN_API void* windows_realloc(void* block, std::size_t size) {
    return std::realloc(block, size);
}
WINDOWS_PLUGIN_API void* windows_recalloc(void* block, std::size_t count, std::size_t size) {
    return _recalloc(block, count, size);
}
WINDOWS_PLUGIN_API void* windows_expand(void* block, std::size_t size) {
    return _expand(block, size);
}
WINDOWS_PLUGIN_API void* windows_aligned_realloc(void* block, std::size_t size,
                                                 std::size_t alignment) {
    return _aligned_realloc(block, size, alignment);
}
WINDOWS_PLUGIN_API void* windows_realloc_dbg(void* block, std::size_t size) {
    return _realloc_dbg(block, size, _NORMAL_BLOCK, nullptr, 0);
}
WINDOWS_PLUGIN_API void* windows_heap_alloc(HANDLE heap, SIZE_T size) {
    return HeapAlloc(heap, 0, size);
}
WINDOWS_PLUGIN_API BOOL windows_heap_free(HANDLE heap, void* block) {
    return HeapFree(heap, 0, block);
}
WINDOWS_PLUGIN_API void* windows_heap_realloc(HANDLE heap, DWORD flags, void* block, SIZE_T size) {
    return HeapReAlloc(heap, flags, block, size);
}
WINDOWS_PLUGIN_API BOOL windows_heap_destroy(HANDLE heap) { return HeapDestroy(heap); }
// HeapDestroy in kernelbase.dll ends in a call through this import.
WINDOWS_PLUGIN_API void windows_replace_rtl_destroy_heap(void* replacement) {
    replace_import(GetModuleHandleW(L"kernelbase.dll"), "RtlDestroyHeap", replacement);
}

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        self_module = instance;
        // mlt.dll is mapped already, but starts after this DLL.
        replace_import(GetModuleHandleW(L"mlt.dll"), "GetModuleFileNameW",
                       reinterpret_cast<void*>(&fake_module_file_name));
#ifdef LOCKED_IMPORTS
        replace_import(GetModuleHandleW(L"mlt.dll"), "VirtualProtect",
                       reinterpret_cast<void*>(&guarded_virtual_protect));
#endif
    }
    return TRUE;
}
