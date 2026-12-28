#include <cstdlib>

namespace {

// Built twice at one fixed address, so that the copies can replace each other.
#ifdef SECOND_VERSION
__declspec(noinline) void* leak_in_second() {
    void* volatile block = std::malloc(40);
    return block;
}
constexpr auto leak = &leak_in_second;
#else
__declspec(noinline) void* leak_in_first() {
    void* volatile block = std::malloc(24);
    return block;
}
constexpr auto leak = &leak_in_first;
#endif

}  // namespace

extern "C" __declspec(dllexport) void* plugin_leak() {
    void* volatile block = leak();
    return block;
}

extern "C" __declspec(dllexport) void plugin_free_twice() {
    void* volatile block = std::malloc(56);
    std::free(block);
    std::free(block);
    // Not a tail call, so the error names this DLL.
    block = nullptr;
}

extern "C" __declspec(dllexport) void* plugin_leak_late() {
    void* volatile block = std::malloc(48);
    return block;
}

extern "C" __declspec(dllexport) void plugin_free(void* block) { std::free(block); }
