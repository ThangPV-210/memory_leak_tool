#include <new.h>

#include <cstdint>
#include <cstdlib>
#include <new>
#include <vector>

#include "scenario.h"
#include "unhooked_crt.h"

namespace {

constexpr std::size_t huge_size = SIZE_MAX / 2;

int* reserve_block = nullptr;
void* aligned_reserve = nullptr;
void* resized_reserve = nullptr;
void* leaked_reserve = nullptr;
void* emptied_reserve = nullptr;

void release_reserves() {
    std::set_new_handler(nullptr);
    delete[] reserve_block;
    _aligned_free(aligned_reserve);
    resized_reserve = std::realloc(resized_reserve, 5'000'000);
    // Size 0 frees the block, so null is not a failure here.
    mlt::test::check(std::realloc(emptied_reserve, 0) == nullptr, "realloc to 0 bytes frees");
    const volatile std::size_t size = huge_size;
    mlt::test::check(std::realloc(leaked_reserve, size) == nullptr, "a huge realloc fails");
}

void reuse_reserve_address() {
    const volatile std::size_t size = huge_size;
    bool reused = false;
    std::vector<void*> blocks;
    for (int round = 0; round < 200 && !reused; ++round) {
        reserve_block = new int[10];
        void* const stale = reserve_block;
        emptied_reserve = std::malloc(500);
        std::set_new_handler(&release_reserves);
        mlt::test::keep(std::malloc(size));
        aligned_reserve = nullptr;
        for (int index = 0; index < 500 && !reused; ++index) {
            // Not seen by mlt, so a stale record at this address would survive.
            blocks.push_back(mlt::test::unseen_recalloc(nullptr, 1, 40));
            reused = blocks.back() == stale;
        }
    }
    mlt::test::check(reused, "the address of the reserve is reused");
    for (void* const block : blocks) {
        std::free(block);
    }
}

}  // namespace

// With new mode 1 the handler runs inside the CRT's malloc, so its frees are nested hooks.
int main() {
    _set_new_mode(1);
    aligned_reserve = _aligned_malloc(300, 16);
    resized_reserve = std::malloc(400);
    leaked_reserve = std::malloc(77);
    reuse_reserve_address();
    std::free(resized_reserve);
    mlt_report();
    return mlt::test::finish();
}
