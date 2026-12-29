#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "raw_export.h"
#include "scenario.h"

namespace {

using HeapAllocFn = void*(WINAPI*)(HANDLE, DWORD, SIZE_T);
using HeapFreeFn = BOOL(WINAPI*)(HANDLE, DWORD, void*);
using MallocFn = void*(__cdecl*)(std::size_t);
using FreeFn = void(__cdecl*)(void*);

#ifdef _DEBUG
constexpr const wchar_t* crt_name = L"ucrtbased.dll";
#else
constexpr const wchar_t* crt_name = L"ucrtbase.dll";
#endif

template <class Function>
Function find_export(const wchar_t* module_name, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(module_name), name));
}

// Returns the ordinal in the form GetProcAddress takes it, or null.
const char* find_ordinal(const wchar_t* module_name, const char* name) {
    const auto* const base = reinterpret_cast<const unsigned char*>(GetModuleHandleW(module_name));
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto* const exports = reinterpret_cast<const IMAGE_EXPORT_DIRECTORY*>(
        base + headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT].VirtualAddress);
    const auto* const names = reinterpret_cast<const DWORD*>(base + exports->AddressOfNames);
    const auto* const ordinals =
        reinterpret_cast<const WORD*>(base + exports->AddressOfNameOrdinals);
    for (DWORD index = 0; index < exports->NumberOfNames; ++index) {
        if (std::strcmp(reinterpret_cast<const char*>(base + names[index]), name) == 0) {
            return MAKEINTRESOURCEA(exports->Base + ordinals[index]);
        }
    }
    return nullptr;
}

}  // namespace

int main() {
    const auto found_malloc = find_export<MallocFn>(crt_name, "malloc");
    const auto found_free = find_export<FreeFn>(crt_name, "free");
    const auto found_heap_alloc = find_export<HeapAllocFn>(L"kernel32.dll", "HeapAlloc");
    const auto found_heap_free = find_export<HeapFreeFn>(L"kernelbase.dll", "HeapFree");
    const auto malloc_by_ordinal =
        find_export<MallocFn>(crt_name, find_ordinal(crt_name, "malloc"));

    mlt::test::keep(found_malloc(71));
    mlt::test::keep(found_heap_alloc(GetProcessHeap(), 0, 72));
    mlt::test::keep(malloc_by_ordinal(73));
    // Freed through a looked up function, so none of these is a leak.
    found_free(std::malloc(24));
    found_heap_free(GetProcessHeap(), 0, HeapAlloc(GetProcessHeap(), 0, 24));

    SetLastError(ERROR_SUCCESS);
    mlt::test::check(find_export<FreeFn>(crt_name, "no such function") == nullptr &&
                         GetLastError() == ERROR_PROC_NOT_FOUND,
                     "a missing export still fails the same way");
    mlt::test::check(find_export<void*>(L"kernel32.dll", "ExitProcess") ==
                         mlt::test::raw_export<void*>(L"kernel32.dll", "ExitProcess"),
                     "ExitProcess also works in another process");
    mlt_report();
    return mlt::test::finish();
}
