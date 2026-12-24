#include <windows.h>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_free_fls_index();

namespace {

bool raises_without_heap() {
    __try {
        mlt::test::keep(HeapAlloc(nullptr, 0, 40));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
    return false;
}

// Uses the heap as another thread does after the debug CRT has cleared its handle.
void use_closed_heap() {
    const char* call = "HeapAlloc works";
    __try {
        void* block = HeapAlloc(nullptr, 0, 40);
        mlt::test::check(block != nullptr, call);
        call = "HeapSize works";
        mlt::test::check(HeapSize(nullptr, 0, block) == 40, call);
        call = "HeapValidate works";
        mlt::test::check(HeapValidate(nullptr, 0, block) != FALSE, call);
        call = "HeapReAlloc works";
        block = HeapReAlloc(nullptr, 0, block, 5000);
        mlt::test::check(block != nullptr, call);
        call = "the block is in the process heap";
        mlt::test::check(HeapSize(GetProcessHeap(), 0, block) == 5000, call);
        call = "HeapFree works";
        mlt::test::check(HeapFree(nullptr, 0, block) != FALSE, call);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        mlt::test::check(false, call);
    }
}

// False once the lock is deleted, since Windows clears it.
bool survives_delete() {
    CRITICAL_SECTION lock;
    InitializeCriticalSection(&lock);
    DeleteCriticalSection(&lock);
    return TryEnterCriticalSection(&lock) != FALSE;
}

}  // namespace

// The CRT frees its FLS index right before it clears the handle and deletes its locks.
int main() {
    mlt::test::check(raises_without_heap(), "a null heap still fails before the CRT closes");
    mlt::test::check(!survives_delete(), "locks are still deleted before the CRT closes");
    plugin_free_fls_index();
    mlt::test::check(raises_without_heap(), "a null heap still fails after a DLL frees an index");
    mlt::test::check(!survives_delete(), "locks are still deleted after a DLL frees an index");
    FlsFree(FlsAlloc(nullptr));
    use_closed_heap();
    mlt::test::check(survives_delete(), "the locks stay usable");
    return mlt::test::finish();
}
