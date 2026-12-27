#include <cstdlib>
#include <unordered_set>
#include <vector>

#include "scenario.h"
#include "unhooked_crt.h"

namespace {

// mlt does not see this _aligned_realloc, so each moved block leaves its old record behind.
void add_stale_addresses(std::unordered_set<void*>& addresses, std::size_t size) {
    for (int index = 0; index < 64; ++index) {
        void* const block = _aligned_malloc(size, 16);
        void* const moved = mlt::test::unseen_aligned_realloc(block, 40000, 16);
        if (moved != block) {
            addresses.insert(block);
        }
        _aligned_free(moved);
    }
}

}  // namespace

// Everything here is valid: a _recalloc that mlt does not see hands out the stale addresses again.
int main() {
    std::unordered_set<void*> stale_addresses;
    int freed_count = 0;
    int resized_count = 0;
    for (std::size_t round = 0; round < 400 && (freed_count == 0 || resized_count == 0); ++round) {
        add_stale_addresses(stale_addresses, 200 + round * 16);
        std::vector<void*> blocks;
        for (std::size_t index = 0; index < 3000; ++index) {
            blocks.push_back(mlt::test::unseen_recalloc(nullptr, 1, 16 + (index % 40) * 16));
        }
        for (void* block : blocks) {
            if (stale_addresses.count(block) != 0) {
                if (freed_count > resized_count) {
                    ++resized_count;
                    block = std::realloc(block, 5000);
                    mlt::test::check(block != nullptr, "realloc of a valid block");
                } else {
                    ++freed_count;
                }
            }
            std::free(block);
        }
    }
    mlt::test::check(freed_count != 0 && resized_count != 0, "stale addresses were reused");
    return mlt::test::finish();
}
