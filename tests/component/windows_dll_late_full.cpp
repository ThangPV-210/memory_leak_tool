#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "late_user.h"
#include "scenario.h"
#include "unhooked_crt.h"
#include "windows_plugin.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

constexpr int log_capacity = 65536;
constexpr std::size_t array_size = 200'000;
constexpr int array_count = 16;
constexpr int max_copy_count = 100;

void* noted_block = nullptr;
void* missed_block = nullptr;
char* missed_arrays[array_count] = {};
char text[array_size] = {};

}  // namespace

void run_on_other_thread() {
    windows_free(noted_block);
    for (int count = 1; count < log_capacity; ++count) {
        windows_free(windows_malloc(16));
    }
    windows_free(missed_block);
    for (char* const missed_array : missed_arrays) {
        windows_free(missed_array);
    }
}

// The records of the arrays are still there, but the address of one belongs to this copy now.
void run_on_exiting_thread() {
    char* copy = nullptr;
    bool found = false;
    for (int count = 0; count < max_copy_count && !found; ++count) {
        copy = mlt::test::unseen_strdup(text);
        found = std::find(std::begin(missed_arrays), std::end(missed_arrays), copy) !=
                std::end(missed_arrays);
    }
    // Not a tail call, or mlt cannot tell which module called free.
    std::free(copy);
    mlt::test::check(found, "_strdup reuses the address of an array");
}

int main() {
    plugin_leak_block();
    noted_block = std::malloc(71);
    missed_block = std::malloc(72);
    for (char*& missed_array : missed_arrays) {
        missed_array = new char[array_size];
    }
    std::memset(text, 'a', array_size - 1);
    start_late_thread();
    return mlt::test::finish();
}
