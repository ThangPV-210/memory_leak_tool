#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "end_process.h"

namespace {

constexpr int exit_code = 7;

// Ends the process while its DLL detaches.
struct EndInDestructor {
    const char* way = "";
    ~EndInDestructor() {
        if (std::strcmp(way, "crash") == 0) {
            *static_cast<volatile int*>(nullptr) = 1;
        } else if (std::strcmp(way, "TerminateProcess") == 0) {
            TerminateProcess(GetCurrentProcess(), exit_code);
        }
        mlt::test::end_process(way, exit_code);
    }
};

EndInDestructor end_in_destructor;

}  // namespace

extern "C" __declspec(dllexport) void plugin_end_in_destructor(const char* way) {
    end_in_destructor.way = way;
}
