#include <windows.h>

#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_keep_block();
extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

constexpr int worker_count = 4;
constexpr DWORD warm_up_ms = 20;

DWORD WINAPI churn_blocks(void*) {
    for (;;) {
        void* volatile block = std::malloc(100);
        std::free(block);
    }
}

}  // namespace

int main() {
    plugin_keep_block();
    plugin_leak_block();
    mlt::test::keep(std::malloc(24));
    for (int index = 0; index < worker_count; ++index) {
        CreateThread(nullptr, 0, &churn_blocks, nullptr, 0, nullptr);
    }
    Sleep(warm_up_ms);
    return mlt::test::finish();
}
