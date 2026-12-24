#include <windows.h>

#include "scenario.h"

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

}  // namespace

// The CRT frees its FLS index right before it clears the handle.
int main() {
    mlt::test::check(raises_without_heap(), "a null heap still fails before the CRT closes");
    FlsFree(FlsAlloc(nullptr));
    use_closed_heap();
    return mlt::test::finish();
}
