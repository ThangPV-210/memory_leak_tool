#include "end_process.h"

// Loaded after mlt.dll.
extern "C" __declspec(dllexport) void late_end_process(const char* name, int exit_code) {
    mlt::test::end_process(name, exit_code);
}
