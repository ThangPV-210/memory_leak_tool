#include <windows.h>

#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef NO_EXIT_OBJECT
// Without the pragmas of mlt.h the exe imports mlt.dll but does not link the exit object.
#define MLT_BUILDING_DLL
#pragma comment(linker, "/include:__imp_mlt_report")
#endif
#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_keep_block();
extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

const char* work = "";
HANDLE work_started = nullptr;

// Ends its loop only when the process kills it, often inside the CRT or HeapFree.
DWORD WINAPI keep_working(void*) {
    std::FILE* null_device = nullptr;
    fopen_s(&null_device, "NUL", "w");
    for (int round = 0;; ++round) {
        if (std::strcmp(work, "setlocale") == 0) {
            std::setlocale(LC_ALL, round % 2 == 0 ? "C" : "en-US");
        } else if (std::strcmp(work, "printf") == 0) {
            std::fprintf(null_device, "%d\n", round);
            std::fflush(null_device);
        } else {
            void* volatile block = std::malloc(100);
            block = std::realloc(block, 5000);
            std::free(block);
        }
        if (round == 100) {
            SetEvent(work_started);
        }
    }
}

}  // namespace

// The thread may own a lock of its static CRT that the exit needs, so mlt must not hold it.
int main(int argc, char** argv) {
    work = argc > 1 ? argv[1] : "";
    work_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    plugin_keep_block();
    plugin_leak_block();
    mlt::test::keep(std::malloc(24));
    CloseHandle(CreateThread(nullptr, 0, &keep_working, nullptr, 0, nullptr));
    WaitForSingleObject(work_started, INFINITE);
    return mlt::test::finish();
}
