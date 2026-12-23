#include "core/heap_table.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <set>
#include <vector>

using mlt::core::HeapTable;
using mlt::core::unknown_heap_id;

namespace {

constexpr std::size_t slot_count = 16;
// Slot 0 is never used.
constexpr std::size_t number_count = slot_count - 1;

const void* fake_heap(std::size_t index) {
    return reinterpret_cast<const void*>((index + 1) * std::uintptr_t{0x10000});
}

class HeapTableTest : public testing::Test {
protected:
    std::vector<HeapTable::Slot> slots_ = std::vector<HeapTable::Slot>(slot_count);
    HeapTable table_{slots_.data(), slot_count};
};

}  // namespace

TEST_F(HeapTableTest, GivesEachHeapOneNumber) {
    EXPECT_EQ(table_.find(fake_heap(0)), unknown_heap_id);
    std::set<std::uint16_t> heap_ids;
    for (std::size_t index = 0; index < number_count; ++index) {
        const std::uint16_t heap_id = table_.add(fake_heap(index));
        EXPECT_NE(heap_id, unknown_heap_id);
        EXPECT_EQ(table_.add(fake_heap(index)), heap_id);
        EXPECT_EQ(table_.find(fake_heap(index)), heap_id);
        EXPECT_TRUE(table_.owns(fake_heap(index), heap_id));
        EXPECT_FALSE(table_.owns(fake_heap(index + 1), heap_id));
        heap_ids.insert(heap_id);
    }
    EXPECT_EQ(heap_ids.size(), number_count);
}

TEST_F(HeapTableTest, FullTableAnswersUnknownUntilANumberIsFreed) {
    for (std::size_t index = 0; index < number_count; ++index) {
        table_.add(fake_heap(index));
    }
    const void* const extra_heap = fake_heap(number_count);
    EXPECT_EQ(table_.add(extra_heap), unknown_heap_id);
    EXPECT_FALSE(table_.owns(extra_heap, unknown_heap_id));
    EXPECT_FALSE(table_.retire(extra_heap));

    ASSERT_TRUE(table_.retire(fake_heap(3)));
    EXPECT_EQ(table_.add(extra_heap), unknown_heap_id);
    table_.release(fake_heap(3));
    EXPECT_NE(table_.add(extra_heap), unknown_heap_id);
}

TEST_F(HeapTableTest, SameHandleGetsANewNumberWhileTheOldOneIsRetired) {
    const void* const heap = fake_heap(0);
    const std::uint16_t old_id = table_.add(heap);
    ASSERT_TRUE(table_.retire(heap));
    EXPECT_EQ(table_.find(heap), unknown_heap_id);
    EXPECT_TRUE(table_.is_retired(heap, old_id));
    EXPECT_TRUE(table_.owns(heap, old_id));
    EXPECT_FALSE(table_.retire(heap));

    const std::uint16_t new_id = table_.add(heap);
    EXPECT_NE(new_id, old_id);
    EXPECT_FALSE(table_.is_retired(heap, new_id));

    table_.release(heap);
    EXPECT_FALSE(table_.is_retired(heap, old_id));
    EXPECT_FALSE(table_.owns(heap, old_id));
    EXPECT_EQ(table_.find(heap), new_id);
}

// A failed HeapDestroy can leave a heap with two numbers; both must go with it later.
TEST_F(HeapTableTest, RestoredHeapKeepsEveryNumber) {
    const void* const heap = fake_heap(0);
    const std::uint16_t first_id = table_.add(heap);
    table_.retire(heap);
    const std::uint16_t second_id = table_.add(heap);
    table_.restore(heap);
    EXPECT_NE(table_.find(heap), unknown_heap_id);
    EXPECT_TRUE(table_.owns(heap, first_id));
    EXPECT_FALSE(table_.is_retired(heap, first_id));

    ASSERT_TRUE(table_.retire(heap));
    EXPECT_TRUE(table_.is_retired(heap, first_id));
    EXPECT_TRUE(table_.is_retired(heap, second_id));
    table_.release(heap);
    EXPECT_FALSE(table_.owns(heap, first_id));
    EXPECT_FALSE(table_.owns(heap, second_id));
}

TEST_F(HeapTableTest, ReleasingKeepsTheOtherHeapsFindable) {
    // One slot short of full, as only an empty slot ends a chain.
    constexpr std::size_t heap_count = number_count - 1;
    for (std::size_t kept = 0; kept < heap_count; ++kept) {
        SCOPED_TRACE(kept);
        std::vector<std::uint16_t> heap_ids;
        for (std::size_t index = 0; index < heap_count; ++index) {
            heap_ids.push_back(table_.add(fake_heap(index)));
        }
        for (std::size_t index = 0; index < heap_count; ++index) {
            if (index != kept) {
                ASSERT_TRUE(table_.retire(fake_heap(index)));
                table_.release(fake_heap(index));
                ASSERT_EQ(table_.find(fake_heap(kept)), heap_ids[kept]);
            }
        }
        table_.retire(fake_heap(kept));
        table_.release(fake_heap(kept));
        // Without cleanup, released slots would make every later search walk the whole table.
        for (const HeapTable::Slot& slot : slots_) {
            EXPECT_EQ(slot, 0u);
        }
    }
}

TEST_F(HeapTableTest, RejectsGarbageHandles) {
    table_.add(fake_heap(0));
    table_.retire(fake_heap(0));
    table_.release(fake_heap(0));
    for (const std::uintptr_t handle :
         {std::uintptr_t{0}, std::uintptr_t{1}, std::uintptr_t{0x10001}}) {
        const auto* const heap = reinterpret_cast<const void*>(handle);
        EXPECT_EQ(table_.add(heap), unknown_heap_id);
        EXPECT_EQ(table_.find(heap), unknown_heap_id);
        EXPECT_FALSE(table_.retire(heap));
        EXPECT_FALSE(table_.owns(heap, unknown_heap_id));
    }
}
