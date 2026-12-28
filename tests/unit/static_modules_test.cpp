#include <gtest/gtest.h>

#include "runtime/static_modules.h"

using mlt::core::make_frame;
using mlt::core::ModuleEntry;
using mlt::runtime::find_static_module;
using mlt::runtime::note_static_module;

namespace {

constexpr std::uintptr_t base = 0x250000000;
constexpr std::size_t image_size = 0x10000;

}  // namespace

// Three DLLs had the same addresses, and the second one has no static CRT.
TEST(StaticModules, FindsTheModuleOfTheFramesGeneration) {
    // mlt keeps a pointer to each.
    static ModuleEntry first{};
    static ModuleEntry third{};
    first.identity = {base, image_size, 1, {}};
    third.identity = {base, image_size, 3, {}};
    third.generation = 2;
    note_static_module(first);
    note_static_module(third);

    for (const std::uintptr_t address : {base, base + image_size - 1}) {
        EXPECT_EQ(find_static_module(make_frame(address, 0)), &first);
        EXPECT_EQ(find_static_module(make_frame(address, 1)), nullptr);
        EXPECT_EQ(find_static_module(make_frame(address, 2)), &third);
    }
    EXPECT_EQ(find_static_module(make_frame(base + image_size, 0)), nullptr);
    EXPECT_EQ(find_static_module(make_frame(base - 1, 2)), nullptr);
}
