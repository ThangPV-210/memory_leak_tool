#include <cstdlib>

#include "new/new_layer.h"
#include "scenario.h"

namespace {

int release_count = 0;

// Work after the calls keeps them from becoming tail calls, which mlt would not blame on this exe.
void* allocate_plain(std::size_t size, std::size_t) {
    void* const block = std::malloc(size);
    mlt::test::keep(block);
    return block;
}

void free_plain(void* ptr) {
    std::free(ptr);
    ++release_count;
}

constexpr mlt::CrtHeap newer_heap{
    mlt::new_layer_version + 1, &allocate_plain, &free_plain, &free_plain, nullptr, nullptr};

}  // namespace

// The exe has the current layer; newer_heap stands in for a DLL with another version.
int main() {
    delete static_cast<int*>(
        mlt_new_allocate(mlt::NewKind::scalar, sizeof(int), 0, &newer_heap, nullptr));
    mlt_new_release(mlt::NewKind::scalar, new int(1), &newer_heap, nullptr);
    mlt::test::keep(new int(2));
    delete[] static_cast<int*>(mlt::test::kept_block);
    mlt_report();
    return mlt::test::finish();
}
