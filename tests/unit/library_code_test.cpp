#include "core/library_code.h"

#include <gtest/gtest.h>

using mlt::core::is_crt_module_name;
using mlt::core::is_library_source;

TEST(LibraryCode, KnowsTheSourcesOfTheCrtAndTheStl) {
    EXPECT_TRUE(is_library_source("D:\\a\\_work\\1\\s\\src\\vctools\\crt\\vcstartup\\src\\x.cpp"));
    EXPECT_TRUE(is_library_source("minkernel\\crts\\ucrt\\src\\appcrt\\heap\\malloc.cpp"));
    EXPECT_TRUE(is_library_source(
        "C:\\Program Files\\Microsoft Visual Studio\\VC\\Tools\\MSVC\\14.44\\include\\xmemory"));
    EXPECT_FALSE(is_library_source("C:\\app\\vctools.cpp"));
    EXPECT_FALSE(is_library_source(""));
}

TEST(LibraryCode, KnowsTheCrtDllsByName) {
    EXPECT_TRUE(is_crt_module_name(L"ucrtbased.dll"));
    EXPECT_TRUE(is_crt_module_name(L"VCRUNTIME140_1.dll"));
    EXPECT_FALSE(is_crt_module_name(L"my_ucrtbase.dll"));
    EXPECT_FALSE(is_crt_module_name(L"ucrt"));
    EXPECT_TRUE(is_crt_module_name("MSVCP140.dll"));
    EXPECT_FALSE(is_crt_module_name("my_msvcp140.dll"));
}
