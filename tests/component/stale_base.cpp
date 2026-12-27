#include <algorithm>
#include <cstdlib>
#include <iterator>

#include "scenario.h"
#include "unhooked_crt.h"

namespace {

constexpr std::size_t stale_capacity = 200;
constexpr std::size_t aligned_size = 200;
constexpr std::size_t wide_alignment = 64;
#ifdef _DEBUG
constexpr int base_index = -2;
#else
constexpr int base_index = -1;
#endif
// What _aligned_malloc adds: room to align, the base address and the debug gap.
constexpr std::size_t aligned_overhead =
    wide_alignment - 1 + sizeof(void*) * static_cast<std::size_t>(-base_index);

// Fixed arrays, since a container would allocate through mlt and could overwrite a stale record.
void* stale_addresses[stale_capacity];
void* aligned_blocks[1000];

// mlt does not see this _recalloc, so each moved block leaves its old record behind.
void make_stale_records(std::size_t size) {
    for (void*& block : stale_addresses) {
        block = std::malloc(size);
    }
    void* moved_blocks[stale_capacity];
    for (std::size_t index = 0; index < stale_capacity; ++index) {
        moved_blocks[index] = mlt::test::unseen_recalloc(stale_addresses[index], 1, 50000);
    }
    for (void* const moved : moved_blocks) {
        // A block that stayed, or landed on a stale address, takes the record with it.
        void* const no_address = nullptr;
        std::replace(std::begin(stale_addresses), std::end(stale_addresses), moved, no_address);
        std::free(moved);
    }
}

bool is_stale(const void* address) {
    return std::find(std::begin(stale_addresses), std::end(stale_addresses), address) !=
           std::end(stale_addresses);
}

void* read_base(void* aligned_block) { return static_cast<void**>(aligned_block)[base_index]; }

// Returns how many of the blocks start, or have their base, at a stale address.
int free_aligned_blocks(std::size_t size, std::size_t alignment, bool checks_base) {
    int hit_count = 0;
    for (void*& block : aligned_blocks) {
        // Not seen either, so the stale record stays.
        block = mlt::test::unseen_aligned_realloc(nullptr, size, alignment);
    }
    for (void* const block : aligned_blocks) {
        hit_count += is_stale(checks_base ? read_base(block) : block) ? 1 : 0;
        _aligned_free(block);
    }
    return hit_count;
}

}  // namespace

// Everything here is valid: aligned blocks land where mlt still has the record of a malloc block.
int main() {
    make_stale_records(aligned_size + aligned_overhead);
    mlt::test::check(free_aligned_blocks(aligned_size, wide_alignment, true) != 0,
                     "an aligned block has a stale base of the same size");

    int hit_count = 0;
    for (std::size_t round = 0; round < 400 && hit_count == 0; ++round) {
        make_stale_records(32 + round * 16);
        hit_count = free_aligned_blocks(100 + round * 48, 16, false);
    }
    mlt::test::check(hit_count != 0, "an aligned block starts at a stale address");
    return mlt::test::finish();
}
