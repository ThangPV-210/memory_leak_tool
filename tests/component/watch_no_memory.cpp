#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <cstring>

#include "replace_import.h"
#include "scenario.h"

// This object must exist before the one of mlt that starts the thread for mlt_watch.
#pragma warning(disable : 4074)
#pragma init_seg(compiler)

// Usage: hello|scan. The thread for mlt_watch gets no memory for its first frame or its first scan.
namespace {

constexpr DWORD run_ms = 3000;

const DWORD main_thread_id = GetCurrentThreadId();
std::atomic<int> allocations_left{std::strstr(GetCommandLineA(), "scan") != nullptr ? 1 : 0};

void* WINAPI allocate_pages(void* address, SIZE_T size, DWORD type, DWORD protection) {
    if (GetCurrentThreadId() != main_thread_id && allocations_left-- <= 0) {
        return nullptr;
    }
    return VirtualAlloc(address, size, type, protection);
}

const bool is_replaced = mlt::test::replace_mlt_import("VirtualAlloc", &allocate_pages);

}  // namespace

int main() {
    mlt::test::check(is_replaced, "mlt.dll allocates through the test");
    mlt::test::keep(std::malloc(24));
    Sleep(run_ms);
    return mlt::test::finish();
}
