#include <windows.h>

#include <atomic>
#include <cstdlib>

#include "lock_holder.h"
#include "scenario.h"

namespace {

constexpr int thread_count = 64;
std::atomic<int> started_count{0};

// Each new stack takes the depot lock, so the threads keep it busy while the process exits.
DWORD WINAPI churn_new_stacks(void*) {
    ++started_count;
    for (;;) {
        std::free(mlt::test::malloc_from_new_stack());
    }
}

}  // namespace

int main() {
    mlt::test::keep(std::malloc(24));
    for (int index = 0; index < thread_count; ++index) {
        CreateThread(nullptr, 0, &churn_new_stacks, nullptr, 0, nullptr);
    }
    while (started_count != thread_count) {
        Sleep(1);
    }
    return mlt::test::finish();
}
