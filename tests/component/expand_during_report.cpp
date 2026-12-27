#include <windows.h>

#include <malloc.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

constexpr int report_count = 20;

void* resized_block = nullptr;
HANDLE first_resize_done = nullptr;

DWORD WINAPI resize_forever(void*) {
    mlt::test::check(_expand(resized_block, 200) == resized_block, "_expand shrinks");
    SetEvent(first_resize_done);
    for (;;) {
        mlt::test::keep(_expand(resized_block, 300));
        mlt::test::keep(_expand(resized_block, 200));
    }
}

}  // namespace

// Every report lists the one block, also while _expand runs on it. With "exit" only the exit
// report prints.
int main(int argc, char** argv) {
    const bool only_exits = argc > 1 && std::strcmp(argv[1], "exit") == 0;
    resized_block = std::malloc(400);
    first_resize_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CreateThread(nullptr, 0, &resize_forever, nullptr, 0, nullptr);
    WaitForSingleObject(first_resize_done, INFINITE);
    for (int report = 0; !only_exits && report < report_count; ++report) {
        mlt_report();
    }
    return mlt::test::finish();
}
