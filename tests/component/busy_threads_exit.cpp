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

// Takes only shard locks.
DWORD WINAPI churn_one_stack(void*) {
    ++started_count;
    for (;;) {
        void* volatile block = std::malloc(16);
        std::free(block);
    }
}

}  // namespace

// With an argument the threads allocate from one stack.
int main(int argument_count, char**) {
    const LPTHREAD_START_ROUTINE churn = argument_count > 1 ? &churn_one_stack : &churn_new_stacks;
    mlt::test::keep(std::malloc(24));
    for (int index = 0; index < thread_count; ++index) {
        CreateThread(nullptr, 0, churn, nullptr, 0, nullptr);
    }
    while (started_count != thread_count) {
        Sleep(1);
    }
    return mlt::test::finish();
}
