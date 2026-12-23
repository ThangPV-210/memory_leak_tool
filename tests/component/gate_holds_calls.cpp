#include <windows.h>

#include <malloc.h>

#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

// Between the 1 second a wrong wait takes off the hold and the 2 seconds of the whole hold.
constexpr DWORD held_ms = 1100;

struct LateCall {
    void (*run)(void* block);
    const char* check_name;
    void* block = nullptr;
    HANDLE start = nullptr;
    HANDLE done = nullptr;
};

volatile std::size_t block_size = 0;

LateCall late_calls[] = {
    {[](void* block) { block_size = _msize(block); }, "_msize is held at the gate"},
    {[](void*) { mlt::test::keep(::operator new(32)); }, "operator new is held at the gate"},
    {[](void* block) { ::operator delete(block); }, "operator delete is held at the gate"},
};

DWORD WINAPI call_when_told(void* context) {
    LateCall& call = *static_cast<LateCall*>(context);
    WaitForSingleObject(call.start, INFINITE);
    call.run(call.block);
    SetEvent(call.done);
    return 0;
}

// Built before the mlt lifetime object, so destroyed past the exit point with the threads alive.
struct LateCaller {
    ~LateCaller() {
        for (const LateCall& call : late_calls) {
            SetEvent(call.start);
        }
        Sleep(held_ms);
        for (const LateCall& call : late_calls) {
            mlt::test::check(WaitForSingleObject(call.done, 0) == WAIT_TIMEOUT, call.check_name);
        }
        mlt::test::finish();
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
LateCaller late_caller;

}  // namespace

int main() {
    plugin_leak_block();
    for (LateCall& call : late_calls) {
        call.block = ::operator new(16);
        call.start = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        call.done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        CreateThread(nullptr, 0, &call_when_told, &call, 0, nullptr);
    }
    return 0;
}
