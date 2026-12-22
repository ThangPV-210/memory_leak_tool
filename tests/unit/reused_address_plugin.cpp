#include <cstddef>

// Built twice at one fixed base; only the frame size of call_back differs.
extern "C" __declspec(dllexport) int call_back(int (*callback)(void*), void* context) {
    // Zeros end a walk that uses the wrong frame size, so it cannot recover by luck.
    volatile char padding[FRAME_PADDING] = {};
    return callback(context) + padding[0];
}
