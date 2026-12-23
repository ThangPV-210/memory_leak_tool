#pragma once

#include <windows.h>

namespace mlt::runtime {

enum class PatchState { set, unknown_code, blocked };

// Sends every call of one ntdll system call stub to a relay, while other threads may run the stub.
class StubPatch {
public:
    // Tries once; later calls return what the first one found.
    PatchState apply(unsigned char* stub, const void* relay);

private:
    SRWLOCK lock_ = SRWLOCK_INIT;
    bool tried_ = false;
    PatchState state_ = PatchState::blocked;
};

// Where the relay continues to run the original stub, after its own mov r10, rcx.
const void* stub_body(const unsigned char* stub);

}  // namespace mlt::runtime
