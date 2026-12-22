#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

using CallFreeFn = void (*)(void* block, void (*free_function)(void*));

// Calls free from the first bytes of a page whose previous page is not readable.
int main() {
    constexpr std::size_t page_size = 0x1000;
    constexpr std::size_t entry_offset = 16;
    auto* const pages = static_cast<unsigned char*>(
        VirtualAlloc(nullptr, 2 * page_size, MEM_RESERVE, PAGE_NOACCESS));
    auto* const code = static_cast<unsigned char*>(
        VirtualAlloc(pages + page_size, page_size, MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    if (code == nullptr) {
        mlt::test::check(false, "code page");
        return mlt::test::finish();
    }
    // call rdx; add rsp, 28h; ret
    constexpr unsigned char call_free[] = {0xff, 0xd2, 0x48, 0x83, 0xc4, 0x28, 0xc3};
    // sub rsp, 28h; jmp to the start of the page
    constexpr unsigned char entry[] = {0x48, 0x83, 0xec, 0x28, 0xeb, 0xea};
    std::memcpy(code, call_free, sizeof(call_free));
    std::memcpy(code + entry_offset, entry, sizeof(entry));
    void (*volatile free_function)(void*) = &std::free;
    reinterpret_cast<CallFreeFn>(code + entry_offset)(new int(3), free_function);
    mlt_report();
    return mlt::test::finish();
}
