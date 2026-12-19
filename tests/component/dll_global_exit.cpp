#include <cstdlib>
#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_keep_block();

int main() {
    plugin_keep_block();
    mlt::test::keep(std::malloc(24));
    return mlt::test::finish();
}
