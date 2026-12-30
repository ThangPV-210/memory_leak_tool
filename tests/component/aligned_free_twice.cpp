#include <malloc.h>

#include <cstddef>
#include <cstdlib>

#include "aligned_base.h"
#include "scenario.h"

namespace {

using mlt::test::aligned_base;
using mlt::test::aligned_header_size;

constexpr std::size_t block_size = 300;
constexpr std::size_t block_alignment = 64;
constexpr std::size_t owner_alignment = 16;
// What _aligned_malloc asks the heap for, so a new owner can get the same memory.
constexpr std::size_t memory_size = block_size + block_alignment - 1 + aligned_header_size;
constexpr int round_count = 20;
constexpr int owners_per_attempt = 500;
constexpr int max_owners = 50 * owners_per_attempt;

void* owners[max_owners];

struct PlainOwner {
    static void* allocate() { return std::malloc(memory_size); }
    static void* base(void* owner) { return owner; }
    static void release(void* owner) { std::free(owner); }
};

struct AlignedOwner {
    static void* allocate() {
        return _aligned_malloc(memory_size - aligned_header_size - owner_alignment + 1,
                               owner_alignment);
    }
    static void* base(void* owner) { return aligned_base(owner); }
    static void release(void* owner) { _aligned_free(owner); }
};

struct ReusedBlock {
    void* freed;
    void* base;
    int owner_count;
};

// Frees an aligned block and gives its memory to a new owner with another address.
// Not inlined, so the block is listed at its own line.
template <class Owner>
__declspec(noinline) ReusedBlock reuse_block() {
    int owner_count = 0;
    while (owner_count < max_owners) {
        void* const block = _aligned_malloc(block_size, block_alignment);
        void* const base = aligned_base(block);
        mlt::test::keep(block);
        _aligned_free(block);
        bool is_reused = false;
        for (int count = 0; count < owners_per_attempt && !is_reused; ++count) {
            void* const owner = Owner::allocate();
            owners[owner_count++] = owner;
            is_reused = Owner::base(owner) == base;
        }
        if (is_reused && owners[owner_count - 1] != mlt::test::kept_block) {
            return {mlt::test::kept_block, base, owner_count};
        }
        // An owner at the old address stays, so the next attempt gets other memory.
    }
    mlt::test::check(false, "a new block gets the memory");
    return {nullptr, nullptr, owner_count};
}

template <class Owner, class Misuse>
void misuse_reused_blocks(Misuse misuse) {
    for (int round = 0; round < round_count; ++round) {
        const ReusedBlock reused = reuse_block<Owner>();
        if (reused.freed == nullptr) {
            return;
        }
        misuse(reused.freed);
        const bool is_owner_live = mlt::test::is_live_base(reused.base);
        mlt::test::check(is_owner_live, "the new owner keeps its memory");
        for (int index = 0; index < reused.owner_count; ++index) {
            if (is_owner_live || index != reused.owner_count - 1) {
                Owner::release(owners[index]);
            }
        }
    }
}

}  // namespace

// The memory of an aligned block belongs to a new block when the old address is freed again.
int main() {
    misuse_reused_blocks<PlainOwner>([](void* freed) { _aligned_free(freed); });
    misuse_reused_blocks<AlignedOwner>([](void* freed) { _aligned_free(freed); });
    misuse_reused_blocks<PlainOwner>([](void* freed) {
        void* const resized = _aligned_realloc(freed, 500, block_alignment);
        mlt::test::check(resized == nullptr, "no resize");
    });
    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
