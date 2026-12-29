#include <windows.h>

#include <malloc.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"
#ifdef WITH_WINDOWS_PLUGIN
#include "windows_plugin.h"
#endif

namespace {

constexpr int report_count = 20;

void* resized_block = nullptr;
HANDLE first_resize_done = nullptr;

#ifdef WITH_WINDOWS_PLUGIN
void* allocate_block() { return HeapAlloc(GetProcessHeap(), 0, 400); }

void* resize_in_place(std::size_t size) {
    return windows_heap_realloc(GetProcessHeap(), HEAP_REALLOC_IN_PLACE_ONLY, resized_block, size);
}
#else
void* allocate_block() { return std::malloc(400); }

void* resize_in_place(std::size_t size) { return _expand(resized_block, size); }
#endif

DWORD WINAPI resize_forever(void*) {
    mlt::test::check(resize_in_place(200) == resized_block, "the block shrinks in place");
    SetEvent(first_resize_done);
    for (;;) {
        mlt::test::keep(resize_in_place(300));
        mlt::test::keep(resize_in_place(200));
    }
}

}  // namespace

// Every report lists the one block, also while a call resizes it in place. With "exit" only the
// exit report prints.
int main(int argc, char** argv) {
    const bool only_exits = argc > 1 && std::strcmp(argv[1], "exit") == 0;
    resized_block = allocate_block();
    first_resize_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CreateThread(nullptr, 0, &resize_forever, nullptr, 0, nullptr);
    WaitForSingleObject(first_resize_done, INFINITE);
    for (int report = 0; !only_exits && report < report_count; ++report) {
        mlt_report();
    }
    return mlt::test::finish();
}
