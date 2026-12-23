#include <windows.h>

#include <cstdlib>

#include "dll_main_plugin.h"
#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

// Long enough for the exit report to reach the loader lock.
constexpr DWORD unload_ms = 500;

HANDLE unload_started = nullptr;

void hold_loader_lock() {
    SetEvent(unload_started);
    Sleep(unload_ms);
}

}  // namespace

// Built with /MT: exit is not hooked, but the plugins use another CRT with its own exit lock.
int main() {
    mlt_version();
    plugin_leak_block();
    mlt::test::load_dll_main_plugin();
    unload_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mlt::test::on_plugin_unload(&hold_loader_lock);
    mlt::test::start_thread(&mlt::test::unload_plugin_and_stay);
    WaitForSingleObject(unload_started, INFINITE);
    return mlt::test::finish();
}
