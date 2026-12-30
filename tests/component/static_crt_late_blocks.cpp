#include <windows.h>

#include <cstdlib>

#include "late_user.h"
#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

// More pairs than the log of mlt has entries.
constexpr int pair_count = 70'000;

void* shared_block = nullptr;

}  // namespace

void run_on_other_thread() {
    for (int count = 0; count < pair_count; ++count) {
        void* const block = std::malloc(16);
        mlt::test::keep(block);
        std::free(block);
    }
    for (int count = 0; count < 3; ++count) {
        mlt::test::keep(std::malloc(333));
    }
    shared_block = std::malloc(334);
}

void run_on_exiting_thread() { std::free(shared_block); }

int main() {
    plugin_leak_block();
    start_late_thread();
    return mlt::test::finish();
}
