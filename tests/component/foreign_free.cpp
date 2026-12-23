#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_use_heap();

// mlt cannot see the frees of the plugin, so it must not list the blocks of the plugin.
int main() {
    plugin_use_heap();
    mlt::test::keep(std::malloc(24));
    mlt_report();
    return mlt::test::finish();
}
