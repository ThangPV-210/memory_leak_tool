#include <corecrt_startup.h>

#include <cstdlib>
#include "scenario.h"

extern "C" __declspec(dllimport) int plugin_run_table(_onexit_table_t* table);

int main(int argument_count, char**) {
    // Never true; keeps the plugin import without running it.
    if (argument_count > 100) {
        plugin_run_table(nullptr);
    }
    mlt::test::keep(std::malloc(24));
    return mlt::test::finish();
}
