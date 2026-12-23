#include <corecrt_startup.h>
#include <process.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

void __cdecl exit_from_handler() { std::exit(0); }

int __cdecl exit_from_table() { std::exit(0); }

void run_own_table() {
    static _onexit_table_t table;
    _initialize_onexit_table(&table);
    _register_onexit_function(&table, &exit_from_table);
    _execute_onexit_table(&table);
}

}  // namespace

int main(int argc, char** argv) {
    const char* const way = argc > 1 ? argv[1] : "";
    mlt::test::keep(std::malloc(24));
    mlt::test::finish();
    if (std::strcmp(way, "own_table") == 0) {
        run_own_table();
    } else if (std::strcmp(way, "quick_exit") == 0) {
        std::at_quick_exit(&exit_from_handler);
        std::quick_exit(0);
    } else {
        _cexit();
    }
    return 0;
}
