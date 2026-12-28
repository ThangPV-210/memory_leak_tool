#include <windows.h>

#include <timeapi.h>

#include <cstdlib>
#include <cstring>

#include "first_scan.h"
#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

// Usage: return|exit|_exit|ExitProcess. Ends while mlt.dll scans all the time.
namespace {

// A scan takes longer than the pause of 1 ms before the next one.
constexpr int block_count = 200'000;

}  // namespace

int main(int argc, char** argv) {
    const char* const way = argc > 1 ? argv[1] : "";
    timeBeginPeriod(1);
    for (int index = 0; index < block_count; ++index) {
        mlt::test::keep(std::malloc(16));
    }
    // The report then waits until the DLL detaches, when Windows has killed the thread of mlt.
    plugin_leak_block();
    if (!mlt::test::wait_for_first_scan()) {
        return 1;
    }
    if (std::strcmp(way, "exit") == 0) {
        std::exit(0);
    }
    if (std::strcmp(way, "_exit") == 0) {
        _exit(0);
    }
    if (std::strcmp(way, "ExitProcess") == 0) {
        ExitProcess(0);
    }
    return 0;
}
