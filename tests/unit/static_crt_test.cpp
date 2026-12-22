#include <gtest/gtest.h>

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "runtime/static_crt.h"

using mlt::runtime::links_static_crt;

namespace {

// PE64 image in a buffer that imports the names from one DLL; an empty name is an ordinal import.
class NamedImportImage {
public:
    explicit NamedImportImage(const std::vector<std::string>& names, bool keeps_names = true) {
        constexpr std::size_t descriptors_offset =
            sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64);
        constexpr std::size_t thunks_offset = 1024;
        const std::size_t names_offset = thunks_offset + (names.size() + 1) * sizeof(std::uint64_t);
        storage_.assign(names_offset / sizeof(std::uint64_t) + names.size() * name_slot_words, 0);

        auto* const dos_header = at<IMAGE_DOS_HEADER>(0);
        dos_header->e_magic = IMAGE_DOS_SIGNATURE;
        dos_header->e_lfanew = static_cast<LONG>(sizeof(IMAGE_DOS_HEADER));
        auto* const nt_headers = at<IMAGE_NT_HEADERS64>(sizeof(IMAGE_DOS_HEADER));
        nt_headers->Signature = IMAGE_NT_SIGNATURE;
        nt_headers->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
        nt_headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress =
            static_cast<DWORD>(descriptors_offset);
        auto* const descriptor = at<IMAGE_IMPORT_DESCRIPTOR>(descriptors_offset);
        descriptor->Name = static_cast<DWORD>(names_offset);
        descriptor->OriginalFirstThunk = keeps_names ? static_cast<DWORD>(thunks_offset) : 0;

        for (std::size_t index = 0; index < names.size(); ++index) {
            auto* const thunk =
                at<IMAGE_THUNK_DATA64>(thunks_offset + index * sizeof(std::uint64_t));
            if (names[index].empty()) {
                thunk->u1.Ordinal = IMAGE_ORDINAL_FLAG64 | 7;
                continue;
            }
            const std::size_t name_offset =
                names_offset + index * name_slot_words * sizeof(std::uint64_t);
            thunk->u1.AddressOfData = name_offset;
            std::memcpy(at<IMAGE_IMPORT_BY_NAME>(name_offset)->Name, names[index].c_str(),
                        names[index].size() + 1);
        }
    }

    const unsigned char* base() const {
        return reinterpret_cast<const unsigned char*>(storage_.data());
    }

private:
    static constexpr std::size_t name_slot_words = 8;

    template <class Header>
    Header* at(std::size_t offset) {
        return reinterpret_cast<Header*>(reinterpret_cast<unsigned char*>(storage_.data()) +
                                         offset);
    }

    std::vector<std::uint64_t> storage_;
};

const std::vector<std::string> static_startup = {"IsValidCodePage", "GetACP", "GetOEMCP",
                                                 "GetCPInfo"};

std::vector<std::string> with(std::vector<std::string> names, const char* extra) {
    names.emplace_back(extra);
    return names;
}

}  // namespace

TEST(StaticCrt, FoundByItsStartupImports) {
    EXPECT_TRUE(links_static_crt(NamedImportImage(with(static_startup, "HeapAlloc")).base()));
}

TEST(StaticCrt, OrdinalImportsAreSkipped) {
    EXPECT_TRUE(links_static_crt(NamedImportImage(with(static_startup, "")).base()));
}

TEST(StaticCrt, EveryStartupImportIsNeeded) {
    for (std::size_t missing = 0; missing < static_startup.size(); ++missing) {
        std::vector<std::string> names = static_startup;
        names[missing] = "HeapAlloc";
        EXPECT_FALSE(links_static_crt(NamedImportImage(names).base())) << static_startup[missing];
    }
}

TEST(StaticCrt, SharedStartupWinsOverTheAppsOwnCodePageCalls) {
    EXPECT_FALSE(links_static_crt(NamedImportImage(with(static_startup, "_initterm")).base()));
}

TEST(StaticCrt, ImageWithoutImportNamesIsNotReported) {
    EXPECT_FALSE(links_static_crt(NamedImportImage({}).base()));
    EXPECT_FALSE(links_static_crt(NamedImportImage(static_startup, false).base()));
    const std::vector<std::uint64_t> not_an_image(64, 0);
    EXPECT_FALSE(links_static_crt(reinterpret_cast<const unsigned char*>(not_an_image.data())));
}
