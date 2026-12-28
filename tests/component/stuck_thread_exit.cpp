#include <windows.h>

#include <new.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "refuse_patching.h"
#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_keep_block();
extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

HANDLE handler_entered = nullptr;

// With new mode 1 the CRT runs this inside its malloc, so the worker never leaves the hook.
int block_forever(std::size_t) {
    SetEvent(handler_entered);
    Sleep(INFINITE);
    return 0;
}

DWORD WINAPI enter_new_handler(void*) {
    mlt::test::keep(std::malloc(SIZE_MAX / 2));
    return 0;
}

}  // namespace

// Any argument leaves out the leaks; late_dll also loads a DLL that mlt cannot hook.
int main(int argc, char** argv) {
    if (argc == 1) {
        plugin_keep_block();
        plugin_leak_block();
        mlt::test::keep(std::malloc(24));
    }
    if (argc > 1 && std::strcmp(argv[1], "late_dll") == 0) {
        mlt::test::check(mlt::test::refuse_patching(), "patching is refused");
        mlt::test::check(LoadLibraryW(L"late_plugin.dll") != nullptr, "late plugin loads");
    }
    handler_entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    _set_new_mode(1);
    _set_new_handler(&block_forever);
    CreateThread(nullptr, 0, &enter_new_handler, nullptr, 0, nullptr);
    WaitForSingleObject(handler_entered, INFINITE);
    return mlt::test::finish();
}
