#include <cstdlib>

namespace {

void* volatile kept_block = nullptr;

}  // namespace

// Imports malloc from the CRT, so mlt patches this module's IAT as well.
extern "C" __declspec(dllexport) void plugin_alloc_and_free() {
    kept_block = std::malloc(32);
    std::free(kept_block);
}

extern "C" __declspec(dllexport) void plugin_leak() { kept_block = std::malloc(40); }
