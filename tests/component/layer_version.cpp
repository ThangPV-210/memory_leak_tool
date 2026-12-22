#include <cstdlib>

#include "new/new_layer.h"
#include "scenario.h"

namespace {

void* allocate_plain(std::size_t size, std::size_t) { return std::malloc(size); }

void free_plain(void* ptr) { std::free(ptr); }

constexpr mlt::CrtHeap newer_heap{
    mlt::new_layer_version + 1, &allocate_plain, &free_plain, &free_plain, nullptr, nullptr};

}  // namespace

// Stands in for an mlt_new.cpp built against another mlt.dll.
int main() {
    for (int index = 0; index < 2; ++index) {
        void* const block = mlt_new_allocate(mlt::NewKind::scalar, 16, 0, &newer_heap, nullptr);
        mlt_new_release(mlt::NewKind::scalar, block, &newer_heap, nullptr);
    }
    mlt::test::keep(mlt_new_allocate(mlt::NewKind::scalar, 24, 0, &newer_heap, nullptr));
    mlt_report();
    return mlt::test::finish();
}
