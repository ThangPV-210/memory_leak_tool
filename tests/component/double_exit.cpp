#include <windows.h>

#include <cstdlib>

#include "dll_main_plugin.h"
#include "scenario.h"

namespace {

HANDLE exit_allowed = nullptr;

DWORD WINAPI exit_from_thread(void*) {
    WaitForSingleObject(exit_allowed, INFINITE);
    std::exit(0);
}

void exit_again() { std::exit(0); }

}  // namespace

int main() {
    mlt::test::keep(std::malloc(24));
    std::atexit(&exit_again);
    exit_allowed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mlt::test::start_thread(&exit_from_thread);
    mlt_version();
    mlt::test::finish();
    SetEvent(exit_allowed);
    return 0;
}
