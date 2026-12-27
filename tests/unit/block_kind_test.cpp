#include "core/block_kind.h"

#include <gtest/gtest.h>

namespace {

using mlt::core::BlockKind;
using mlt::core::check_pair;
using mlt::core::PairStatus;
using mlt::core::ReleaseForm;

constexpr BlockKind all_kinds[] = {BlockKind::malloc_block,      BlockKind::aligned_malloc_block,
                                   BlockKind::heap_block,        BlockKind::new_scalar,
                                   BlockKind::new_array,         BlockKind::aligned_new_scalar,
                                   BlockKind::aligned_new_array, BlockKind::debug_malloc_block};

constexpr ReleaseForm all_forms[] = {ReleaseForm::free_call,
                                     ReleaseForm::realloc_call,
                                     ReleaseForm::aligned_free_call,
                                     ReleaseForm::delete_scalar,
                                     ReleaseForm::delete_array,
                                     ReleaseForm::aligned_delete_scalar,
                                     ReleaseForm::aligned_delete_array,
                                     ReleaseForm::aligned_realloc_call};

}  // namespace

TEST(BlockKind, ChecksEveryPair) {
    constexpr PairStatus ok = PairStatus::match;
    constexpr PairStatus bad = PairStatus::mismatch;
    constexpr PairStatus maybe = PairStatus::ambiguous;
    // Rows follow all_kinds, columns follow all_forms.
    constexpr PairStatus expected[8][8] = {
        {ok, ok, bad, maybe, maybe, bad, bad, bad},  {bad, bad, ok, bad, bad, maybe, maybe, ok},
        {ok, ok, bad, maybe, maybe, bad, bad, bad},  {maybe, maybe, bad, ok, bad, bad, bad, bad},
        {maybe, maybe, bad, bad, ok, bad, bad, bad}, {bad, bad, maybe, bad, bad, ok, bad, maybe},
        {bad, bad, maybe, bad, bad, bad, ok, maybe}, {ok, ok, bad, ok, ok, bad, bad, bad}};
    for (int row = 0; row < 8; ++row) {
        for (int column = 0; column < 8; ++column) {
            EXPECT_EQ(check_pair(all_kinds[row], all_forms[column]), expected[row][column])
                << name_of(all_kinds[row]) << " / " << name_of(all_forms[column]);
        }
    }
}

TEST(BlockKind, HeapFunctionOnEitherSideUsesTheHeapApi) {
    using mlt::core::uses_heap_api;
    EXPECT_TRUE(uses_heap_api(BlockKind::heap_block, ReleaseForm::free_call));
    EXPECT_TRUE(uses_heap_api(BlockKind::malloc_block, ReleaseForm::heap_free_call));
    EXPECT_TRUE(uses_heap_api(BlockKind::malloc_block, ReleaseForm::heap_realloc_call));
    EXPECT_FALSE(uses_heap_api(BlockKind::new_scalar, ReleaseForm::free_call));
}
