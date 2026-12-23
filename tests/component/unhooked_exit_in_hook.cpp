#include <windows.h>

#include <new.h>

#include <cstdint>
#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

// Between the 1 second a wrong wait takes off the hold and the 2 seconds of the whole hold.
constexpr DWORD held_ms = 1100;

#ifdef _DEBUG
constexpr const wchar_t* crt_name = L"ucrtbased.dll";
#else
constexpr const wchar_t* crt_name = L"ucrtbase.dll";
#endif

HANDLE gate_closed = nullptr;
HANDLE malloc_done = nullptr;

DWORD WINAPI malloc_past_gate(void*) {
    WaitForSingleObject(gate_closed, INFINITE);
    mlt::test::keep(std::malloc(16));
    SetEvent(malloc_done);
    return 0;
}

// Runs inside the malloc hook; exit does not come from the import table, so mlt cannot see it.
int exit_in_new_handler(std::size_t) {
    const FARPROC unhooked_exit = GetProcAddress(GetModuleHandleW(crt_name), "exit");
    reinterpret_cast<void(__cdecl*)(int)>(unhooked_exit)(0);
    return 0;
}

// Built before the mlt lifetime object, so destroyed past the exit point with the threads alive.
struct GateCheck {
    ~GateCheck() {
        SetEvent(gate_closed);
        mlt::test::check(WaitForSingleObject(malloc_done, held_ms) == WAIT_TIMEOUT,
                         "the gate did not wait for the exiting thread");
        mlt::test::finish();
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
GateCheck gate_check;

}  // namespace

int main() {
    plugin_leak_block();
    gate_closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    malloc_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CreateThread(nullptr, 0, &malloc_past_gate, nullptr, 0, nullptr);
    _set_new_mode(1);
    _set_new_handler(&exit_in_new_handler);
    mlt::test::keep(std::malloc(SIZE_MAX / 2));
    mlt::test::check(false, "new handler did not exit");
    return mlt::test::finish();
}
