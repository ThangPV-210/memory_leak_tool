#include <windows.h>

#include <malloc.h>

#include <cstddef>
#include <cstring>
#include <initializer_list>

#include "scenario.h"

namespace {

#ifdef _DEBUG
constexpr const wchar_t* crt_name = L"ucrtbased.dll";
#else
constexpr const wchar_t* crt_name = L"ucrtbase.dll";
#endif
constexpr SIZE_T block_size = 40'000;
constexpr SIZE_T aligned_size = 30'000;
constexpr SIZE_T max_header_size = 4096;
constexpr int max_shift_count = 24;

template <class Function>
Function unhooked(const wchar_t* module, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(module), name));
}

const auto unseen_heap_alloc =
    unhooked<void*(WINAPI*)(HANDLE, DWORD, SIZE_T)>(L"kernel32.dll", "HeapAlloc");
// mlt also hooks the imports of kernel32 and kernelbase.
const auto unseen_heap_free =
    unhooked<BOOLEAN(NTAPI*)(HANDLE, DWORD, void*)>(L"ntdll.dll", "RtlFreeHeap");
const auto unseen_aligned_malloc =
    unhooked<void*(__cdecl*)(std::size_t, std::size_t)>(crt_name, "_aligned_malloc");
const auto unseen_aligned_free = unhooked<void(__cdecl*)(void*)>(crt_name, "_aligned_free");

// Returns an aligned block at an address where mlt still has the record of a HeapAlloc block.
void* allocate_at_stale_address() {
    const HANDLE heap = GetProcessHeap();
    void* const first = HeapAlloc(heap, 0, block_size);
    void* const stale = HeapAlloc(heap, 0, block_size);
    void* const last = HeapAlloc(heap, 0, block_size);
    const std::ptrdiff_t distance = static_cast<char*>(stale) - static_cast<char*>(first);
    for (void* const block : {first, stale, last}) {
        unseen_heap_free(heap, 0, block);
    }
    if (distance < static_cast<std::ptrdiff_t>(block_size) ||
        distance > static_cast<std::ptrdiff_t>(block_size + max_header_size)) {
        return nullptr;
    }
    // A shorter block in front moves the aligned one down to the stale address.
    for (int shift = 0; shift < max_shift_count; ++shift) {
        void* const front = unseen_heap_alloc(heap, 0, distance - 16 * shift);
        void* const block = unseen_aligned_malloc(aligned_size, 16);
        unseen_heap_free(heap, 0, front);
        if (block == stale) {
            return block;
        }
        unseen_aligned_free(block);
    }
    return nullptr;
}

}  // namespace

// The last call is valid, whatever the record says.
int main() {
    void* block = nullptr;
    for (int round = 0; round < 2000 && block == nullptr; ++round) {
        block = allocate_at_stale_address();
    }
    mlt::test::check(block != nullptr, "an aligned block gets a stale address");
    if (block != nullptr) {
        std::memset(block, 1, aligned_size);
        _aligned_free(block);
    }
    mlt::test::check(HeapValidate(GetProcessHeap(), 0, nullptr) != FALSE, "the heap is intact");
    return mlt::test::finish();
}
