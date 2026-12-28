#include <gtest/gtest.h>

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <iterator>

#include "runtime/module_identity.h"

using mlt::core::ModuleIdentity;
using mlt::runtime::read_module_identity;

namespace {

ModuleIdentity load_and_read(const wchar_t* name) {
    const HMODULE plugin = LoadLibraryW(name);
    EXPECT_NE(plugin, nullptr);
    const ModuleIdentity identity =
        read_module_identity(reinterpret_cast<const unsigned char*>(plugin));
    FreeLibrary(plugin);
    return identity;
}

bool has_guid(const ModuleIdentity& identity) {
    return std::any_of(std::begin(identity.pdb_guid), std::end(identity.pdb_guid),
                       [](unsigned char byte) { return byte != 0; });
}

}  // namespace

TEST(ModuleIdentity, TellsTwoDllsAtTheSameAddressApart) {
    const ModuleIdentity small_plugin = load_and_read(L"small_frame_plugin.dll");
    const ModuleIdentity large_plugin = load_and_read(L"large_frame_plugin.dll");
    EXPECT_EQ(small_plugin.base, large_plugin.base);
    EXPECT_NE(small_plugin.size, 0u);
    EXPECT_TRUE(has_guid(small_plugin));
    EXPECT_NE(
        std::memcmp(small_plugin.pdb_guid, large_plugin.pdb_guid, sizeof(small_plugin.pdb_guid)),
        0);
}

TEST(ModuleIdentity, LeavesOtherImagesEmpty) {
    const IMAGE_DOS_HEADER not_an_image{};
    const ModuleIdentity identity =
        read_module_identity(reinterpret_cast<const unsigned char*>(&not_an_image));
    EXPECT_EQ(identity.base, reinterpret_cast<std::uintptr_t>(&not_an_image));
    EXPECT_EQ(identity.size, 0u);
    EXPECT_FALSE(has_guid(identity));
}
