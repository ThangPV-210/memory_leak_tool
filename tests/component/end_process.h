#pragma once

#include <windows.h>

#include <cstdlib>
#include <cstring>

namespace mlt::test {

// Ends the process through the import of the caller; returns when the name is unknown.
inline void end_process(const char* name, int exit_code) {
    if (std::strcmp(name, "exit") == 0) {
        std::exit(exit_code);
    } else if (std::strcmp(name, "_exit") == 0) {
        _exit(exit_code);
    } else if (std::strcmp(name, "_Exit") == 0) {
        std::_Exit(exit_code);
    } else if (std::strcmp(name, "quick_exit") == 0) {
        std::quick_exit(exit_code);
    } else if (std::strcmp(name, "ExitProcess") == 0) {
        ExitProcess(static_cast<UINT>(exit_code));
    }
}

}  // namespace mlt::test
