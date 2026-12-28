#include <windows.h>

#include <cstdlib>
#include <thread>

#include "scenario.h"

namespace {

struct GlobalBuffer {
    void* block = nullptr;
    ~GlobalBuffer() { std::free(block); }
};

GlobalBuffer global_buffer;

void resize_and_free() {
    for (int round = 0; round < 2000; ++round) {
        void* volatile block = std::malloc(100);
        block = std::realloc(block, 5000);
        std::free(block);
    }
}

}  // namespace

// A joined thread has freed all its blocks and a destructor frees the last one, so nothing leaks.
int main() {
    global_buffer.block = std::malloc(48);
    std::thread worker(resize_and_free);
    worker.join();
    return mlt::test::finish();
}
