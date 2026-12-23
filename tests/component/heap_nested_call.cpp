#include <windows.h>

#include <new.h>

#include <cstdint>
#include <cstdlib>

#include "scenario.h"

namespace {

void* reserve = nullptr;
void* resized_reserve = nullptr;

// With new mode 1 the CRT runs this inside its malloc, so mlt only lets the calls through.
int free_reserve(std::size_t) {
    HeapFree(GetProcessHeap(), 0, reserve);
    void* const grown =
        HeapReAlloc(GetProcessHeap(), HEAP_REALLOC_IN_PLACE_ONLY, resized_reserve, SIZE_T{1} << 30);
    mlt::test::check(grown == nullptr, "HeapReAlloc cannot grow in place");
    mlt::test::keep(HeapAlloc(GetProcessHeap(), 0, 72));
    return 0;
}

}  // namespace

int main() {
    reserve = HeapAlloc(GetProcessHeap(), 0, 24);
    resized_reserve = HeapAlloc(GetProcessHeap(), 0, 40);
    _set_new_mode(1);
    _set_new_handler(&free_reserve);
    mlt::test::check(std::malloc(SIZE_MAX / 2) == nullptr, "malloc of a huge block fails");
    mlt_report();
    return mlt::test::finish();
}
