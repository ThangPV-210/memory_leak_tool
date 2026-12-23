#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_keep_block();
extern "C" __declspec(dllimport) void plugin_leak_block();

// Refers to mlt.dll first, so the plugin starts after it and detaches before it.
int main() {
    mlt_version();
    plugin_keep_block();
    plugin_leak_block();
    mlt::test::keep(std::malloc(24));
    return mlt::test::finish();
}
