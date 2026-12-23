#include <windows.h>

#include <cstdlib>

#include "dll_main_plugin.h"
#include "scenario.h"

namespace {

// Long enough for mlt_report to wait for the loader lock inside DbgHelp.
constexpr DWORD report_head_start_ms = 300;

HANDLE dll_main_entered = nullptr;

void exit_in_dll_main() {
    SetEvent(dll_main_entered);
    Sleep(report_head_start_ms);
    std::exit(mlt::test::finish());
}

DWORD WINAPI stay(void*) {
    Sleep(INFINITE);
    return 0;
}

}  // namespace

int main() {
    mlt::test::keep(std::malloc(24));
    mlt::test::load_dll_main_plugin();
    dll_main_entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mlt::test::on_plugin_thread_attach(&exit_in_dll_main);
    mlt::test::start_thread(&stay);
    WaitForSingleObject(dll_main_entered, INFINITE);
    mlt_report();
    Sleep(INFINITE);
}
