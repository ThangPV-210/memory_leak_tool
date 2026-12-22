#include <cstddef>

// Built twice at one fixed base; only the frame size of call_back differs.
extern "C" __declspec(dllexport) int call_back(int (*callback)(void*), void* context) {
    volatile char padding[FRAME_PADDING];
    padding[0] = 0;
    return callback(context) + padding[0];
}
