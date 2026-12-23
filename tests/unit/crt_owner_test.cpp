#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>

#include "core/crt_owner.h"

using mlt::core::BlockOwner;
using mlt::core::CodeFrame;
using mlt::core::CodeOrigin;
using mlt::core::debug_block_overhead;
using mlt::core::DebugBlock;
using mlt::core::origin_of;
using mlt::core::OwnerSearch;
using mlt::core::parse_debug_block;

namespace {

constexpr std::size_t use_offset = 28;
constexpr std::size_t size_offset = 32;
constexpr std::size_t guard_offset = 44;
constexpr std::size_t data_offset = 48;

// A block of 24 bytes as the debug heap lays it out.
class DebugImage {
public:
    explicit DebugImage(std::uint32_t block_use) {
        bytes_.fill(0xCD);
        write(use_offset, block_use);
        write(size_offset, data_size);
        std::memset(bytes_.data() + guard_offset, 0xFD, 4);
        std::memset(bytes_.data() + data_offset + data_size, 0xFD, 4);
    }

    template <class Value>
    void write(std::size_t offset, Value value) {
        std::memcpy(bytes_.data() + offset, &value, sizeof(value));
    }

    bool parse(DebugBlock& parsed) const {
        return parse_debug_block(bytes_.data(), bytes_.size(), parsed);
    }
    const void* data() const { return bytes_.data(); }

    static constexpr std::size_t data_size = 24;

private:
    std::array<unsigned char, data_size + debug_block_overhead> bytes_{};
};

const std::string ucrt = "minkernel\\crts\\ucrt\\src\\appcrt\\";
const std::string vctools = "D:\\a\\_work\\1\\s\\src\\vctools\\crt\\";
const std::string malloc_file = ucrt + "heap\\malloc_base.cpp";
const std::string new_file = vctools + "vcstartup\\src\\heap\\new_scalar.cpp";
const std::string stdio_file = ucrt + "stdio\\_file.cpp";
const std::string locale_file = ucrt + "locale\\wsetlocale.cpp";
const std::string strdup_file = ucrt + "string\\strdup.cpp";
const std::string initterm_file = ucrt + "startup\\initterm.cpp";
const std::string stl_source = vctools + "github\\stl\\src\\locale.cpp";
const std::string vector_file =
    "C:\\Program Files\\Microsoft Visual "
    "Studio\\2022\\VC\\Tools\\MSVC\\14.44.35207\\include\\vector";
const std::string user_file = "D:\\app\\main.cpp";

const CodeFrame malloc_frame{"_malloc_base", malloc_file};
const CodeFrame initterm_frame{"_initterm", initterm_file};
const CodeFrame main_frame{"main", user_file};

BlockOwner owner_of(std::initializer_list<CodeFrame> frames, std::size_t lost_at = SIZE_MAX) {
    OwnerSearch search;
    std::size_t index = 0;
    for (const CodeFrame& frame : frames) {
        if (search.add(frame, index++ != lost_at)) {
            break;
        }
    }
    return search.finish();
}

}  // namespace

TEST(DebugBlock, ReadsOwnerAndUserSize) {
    // _NORMAL_BLOCK, _CLIENT_BLOCK with a subtype, and _IGNORE_BLOCK.
    for (const std::uint32_t block_use : {1u, 0x70004u, 0u}) {
        DebugBlock parsed{};
        ASSERT_TRUE(DebugImage(block_use).parse(parsed));
        EXPECT_EQ(parsed.user_size, DebugImage::data_size);
        EXPECT_EQ(parsed.owner, BlockOwner::user);
    }
    // _CRT_BLOCK, also with a subtype, and _FREE_BLOCK.
    for (const std::uint32_t block_use : {2u, 0x10002u, 3u}) {
        DebugBlock parsed{};
        ASSERT_TRUE(DebugImage(block_use).parse(parsed));
        EXPECT_EQ(parsed.owner, BlockOwner::crt);
    }
}

TEST(DebugBlock, RejectsOtherContents) {
    DebugBlock parsed{};
    DebugImage wrong_size(2);
    wrong_size.write(size_offset, DebugImage::data_size + 1);
    EXPECT_FALSE(wrong_size.parse(parsed));
    DebugImage wrong_guard(2);
    wrong_guard.write(guard_offset, std::uint8_t{0});
    EXPECT_FALSE(wrong_guard.parse(parsed));
    DebugImage wrong_tail(2);
    wrong_tail.write(data_offset + DebugImage::data_size + 3, std::uint8_t{0});
    EXPECT_FALSE(wrong_tail.parse(parsed));
    EXPECT_FALSE(parse_debug_block(wrong_tail.data(), debug_block_overhead - 1, parsed));
}

TEST(CodeOrigin, FollowsTheSourcePath) {
    EXPECT_EQ(origin_of(malloc_frame), CodeOrigin::allocator);
    EXPECT_EQ(origin_of({"operator new", new_file}), CodeOrigin::allocator);
    EXPECT_EQ(origin_of({"std::vector<int>::reserve", vector_file}), CodeOrigin::header);
    EXPECT_EQ(origin_of({"__acrt_initialize_stdio", stdio_file}), CodeOrigin::crt);
    EXPECT_EQ(origin_of(initterm_frame), CodeOrigin::runner);
    EXPECT_EQ(origin_of(main_frame), CodeOrigin::user);
    EXPECT_EQ(origin_of({"some_export", ""}), CodeOrigin::unknown);
}

TEST(OwnerSearch, UserFrameFirstIsTheUser) {
    EXPECT_EQ(owner_of({malloc_frame, main_frame}), BlockOwner::user);
    EXPECT_EQ(owner_of({malloc_frame,
                        {"operator new", new_file},
                        {"std::vector<int>::reserve", vector_file},
                        main_frame}),
              BlockOwner::user);
    // The user's constructor runs below the CRT startup.
    EXPECT_EQ(
        owner_of({malloc_frame, {"`dynamic initializer for 'cache''", user_file}, initterm_frame}),
        BlockOwner::user);
}

TEST(OwnerSearch, LostFrameKeepsAUserFrame) {
    EXPECT_EQ(owner_of({malloc_frame, main_frame}, 1), BlockOwner::user);
}

TEST(OwnerSearch, KeepingFunctionIsTheCrt) {
    EXPECT_EQ(owner_of({malloc_frame, {"__acrt_initialize_stdio", stdio_file}, initterm_frame}),
              BlockOwner::crt);
    // Whatever public function the user called.
    EXPECT_EQ(owner_of({malloc_frame,
                        {"__acrt_stdio_allocate_buffer_nolock", ucrt + "stdio\\_getbuf.cpp"},
                        {"fputs", ucrt + "stdio\\fputs.cpp"},
                        main_frame}),
              BlockOwner::crt);
    EXPECT_EQ(owner_of({malloc_frame,
                        {"<lambda_1>::operator()", ucrt + "startup\\onexit.cpp"},
                        {"_register_onexit_function", ucrt + "startup\\onexit.cpp"},
                        main_frame}),
              BlockOwner::crt);
}

TEST(OwnerSearch, KnownEntryIsTheCrt) {
    EXPECT_EQ(
        owner_of(
            {malloc_frame, {"some_helper", locale_file}, {"setlocale", locale_file}, main_frame}),
        BlockOwner::crt);
    EXPECT_EQ(owner_of({malloc_frame,
                        {"std::locale::_Init", stl_source},
                        {"std::locale::locale", vector_file},
                        main_frame}),
              BlockOwner::crt);
    EXPECT_EQ(owner_of({malloc_frame,
                        {"some_helper", stdio_file},
                        {"__acrt_initialize", stdio_file},
                        initterm_frame}),
              BlockOwner::crt);
}

TEST(OwnerSearch, GivingFunctionIsTheUser) {
    EXPECT_EQ(owner_of({malloc_frame, {"_strdup", strdup_file}, main_frame}), BlockOwner::user);
    EXPECT_EQ(owner_of({malloc_frame,
                        {"some_helper", locale_file},
                        {"_wcreate_locale", locale_file},
                        main_frame}),
              BlockOwner::user);
}

TEST(OwnerSearch, UnlistedCrtFunctionIsUnknown) {
    EXPECT_EQ(
        owner_of({malloc_frame, {"_new_function", ucrt + "misc\\new_function.cpp"}, main_frame}),
        BlockOwner::unknown);
    // The name must match as a whole.
    EXPECT_EQ(owner_of({malloc_frame, {"setlocale_copy", locale_file}, main_frame}),
              BlockOwner::unknown);
}

TEST(OwnerSearch, LostFrameHidesNothing) {
    // A user function that ends in a jump to malloc leaves only its caller.
    EXPECT_EQ(owner_of({malloc_frame, {"__acrt_initialize_stdio", stdio_file}, initterm_frame}, 1),
              BlockOwner::unknown);
    EXPECT_EQ(owner_of({malloc_frame,
                        {"std::vector<int>::reserve", vector_file},
                        {"__acrt_initialize_stdio", stdio_file},
                        initterm_frame},
                       1),
              BlockOwner::unknown);
    // Past the function that allocates, only the CRT's own frames can be missing.
    EXPECT_EQ(owner_of({malloc_frame,
                        {"__acrt_initialize_stdio", stdio_file},
                        {"__acrt_start", stdio_file},
                        initterm_frame},
                       2),
              BlockOwner::crt);
}

TEST(OwnerSearch, NothingButRunnersIsUnknown) {
    EXPECT_EQ(owner_of({malloc_frame, initterm_frame}), BlockOwner::unknown);
    EXPECT_EQ(owner_of({malloc_frame, {"qsort", ucrt + "stdlib\\qsort.cpp"}, main_frame}),
              BlockOwner::unknown);
    // Not the entry of a run of CRT functions, though its name looks internal.
    EXPECT_EQ(owner_of({malloc_frame,
                        {"new_crt_function", stdio_file},
                        {"__scrt_common_main_seh", ucrt + "startup\\exe_common.inl"}}),
              BlockOwner::unknown);
}

TEST(OwnerSearch, MissingSymbolsAreUnknown) {
    EXPECT_EQ(owner_of({}), BlockOwner::unknown);
    EXPECT_EQ(owner_of({malloc_frame}), BlockOwner::unknown);
    EXPECT_EQ(owner_of({malloc_frame, {"", ""}, main_frame}), BlockOwner::unknown);
    EXPECT_EQ(owner_of({malloc_frame, {"some_export", ""}, main_frame}), BlockOwner::unknown);
}
