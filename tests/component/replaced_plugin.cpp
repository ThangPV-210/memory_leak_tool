#include <cstdlib>

// Built twice at one fixed address, so that the copies can replace each other.
extern "C" __declspec(dllexport) __declspec(noinline) void* plugin_leak() {
#ifdef SECOND_VERSION
    void* const block = std::malloc(40);
#else
    void* const block = std::malloc(24);
#endif
    return block;
}
