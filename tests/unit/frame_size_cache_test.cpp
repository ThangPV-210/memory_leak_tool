#include <gtest/gtest.h>

#include <memory>

#include "runtime/frame_size_cache.h"

using mlt::runtime::FrameSizeCache;

namespace {

constexpr std::uint64_t code_address = 0x7ff6'1234'5678;
constexpr std::uint64_t generation_cycle = 0x10000;
constexpr std::uint64_t not_cached = ~std::uint64_t{0};

class FrameSizeCacheTest : public testing::Test {
protected:
    std::uint64_t find_now(std::uint64_t address) const {
        std::uint64_t step = 0;
        return cache_->find(address, cache_->generation(), step) ? step : not_cached;
    }
    void store_now(std::uint64_t address, std::uint64_t step) {
        cache_->store(address, cache_->generation(), step);
    }

    // Too large for the stack.
    std::unique_ptr<FrameSizeCache> cache_ = std::make_unique<FrameSizeCache>();
};

}  // namespace

TEST_F(FrameSizeCacheTest, FindsEveryStepItStored) {
    EXPECT_EQ(find_now(code_address), not_cached);
    for (const std::uint64_t step :
         {std::uint64_t{1}, std::uint64_t{5}, FrameSizeCache::max_step}) {
        store_now(code_address, step);
        EXPECT_EQ(find_now(code_address), step);
        EXPECT_EQ(find_now(code_address + 1), not_cached);
    }
}

// An empty entry must not pass for a cached one, whatever address asks.
TEST_F(FrameSizeCacheTest, EmptyCacheHasNoAddress) {
    int found_count = 0;
    // Each step moves the hash to the next index and keeps its low 32 bits zero.
    for (std::uint64_t index = 0; index < FrameSizeCache::capacity; ++index) {
        found_count += find_now(index << 32) != not_cached ? 1 : 0;
    }
    EXPECT_EQ(found_count, 0);
}

TEST_F(FrameSizeCacheTest, ForgetsStepsFromBeforeAChange) {
    store_now(code_address, 5);
    cache_->forget_all();
    EXPECT_EQ(find_now(code_address), not_cached);
    store_now(code_address, 7);
    EXPECT_EQ(find_now(code_address), 7u);
}

TEST_F(FrameSizeCacheTest, StoreThatOutlastsAChangeIsVoid) {
    const std::uint64_t old_generation = cache_->generation();
    cache_->forget_all();
    cache_->store(code_address, old_generation, 5);
    EXPECT_EQ(find_now(code_address), not_cached);
}

// The number of a generation comes back after a cycle, but no entry may live that long.
TEST_F(FrameSizeCacheTest, OldStepsStayForgottenWhenTheGenerationComesBack) {
    for (const std::uint64_t first_generation : {0, 1, 0x7fff, 0x8000, 0xffff}) {
        cache_ = std::make_unique<FrameSizeCache>();
        for (std::uint64_t change = 0; change < first_generation; ++change) {
            cache_->forget_all();
        }
        for (std::uint64_t index = 0; index < FrameSizeCache::capacity; ++index) {
            store_now((index << 32) + code_address % (std::uint64_t{1} << 32), 5);
        }
        for (std::uint64_t change = 0; change < generation_cycle; ++change) {
            cache_->forget_all();
        }
        int found_count = 0;
        for (std::uint64_t index = 0; index < FrameSizeCache::capacity; ++index) {
            const std::uint64_t address = (index << 32) + code_address % (std::uint64_t{1} << 32);
            found_count += find_now(address) != not_cached ? 1 : 0;
        }
        EXPECT_EQ(found_count, 0) << "first generation " << first_generation;
    }
}

// A store that ends after its entry was swept must be gone too when the generation comes back.
TEST_F(FrameSizeCacheTest, LateStoresStayForgottenWhenTheGenerationComesBack) {
    const std::uint64_t old_generation = cache_->generation();
    cache_->forget_all();
    for (std::uint64_t index = 0; index < FrameSizeCache::capacity; ++index) {
        cache_->store(index << 32, old_generation, 5);
    }
    for (std::uint64_t change = 1; change < generation_cycle; ++change) {
        cache_->forget_all();
    }
    int found_count = 0;
    for (std::uint64_t index = 0; index < FrameSizeCache::capacity; ++index) {
        found_count += find_now(index << 32) != not_cached ? 1 : 0;
    }
    EXPECT_EQ(found_count, 0);
}
