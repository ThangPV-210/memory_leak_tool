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
        const std::size_t names_offset = thunks_offset + (names.size() + 1) * sizeof(std::uint64_t);
        storage_.assign(names_offset / sizeof(std::uint64_t) + names.size() * name_slot_words, 0);

        auto* const dos_header = at<IMAGE_DOS_HEADER>(0);
        dos_header->e_magic = IMAGE_DOS_SIGNATURE;
        dos_header->e_lfanew = static_cast<LONG>(sizeof(IMAGE_DOS_HEADER));
        auto* const nt_headers = at<IMAGE_NT_HEADERS64>(sizeof(IMAGE_DOS_HEADER));
        nt_headers->Signature = IMAGE_NT_SIGNATURE;
        nt_headers->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
        nt_headers->OptionalHeader.SizeOfHeaders = static_cast<DWORD>(thunks_offset);
        nt_headers->OptionalHeader.SizeOfImage =
            static_cast<DWORD>(storage_.size() * sizeof(std::uint64_t));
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

    IMAGE_IMPORT_DESCRIPTOR& descriptor(std::size_t index) {
        return at<IMAGE_IMPORT_DESCRIPTOR>(descriptors_offset)[index];
    }

    IMAGE_THUNK_DATA64& thunk_at(std::size_t offset) { return *at<IMAGE_THUNK_DATA64>(offset); }

    IMAGE_THUNK_DATA64& thunk(std::size_t index) {
        return thunk_at(thunks_offset + index * sizeof(IMAGE_THUNK_DATA64));
    }

    std::size_t size() const { return storage_.size() * sizeof(std::uint64_t); }

    const unsigned char* base() const {
        return reinterpret_cast<const unsigned char*>(storage_.data());
    }

private:
    static constexpr std::size_t descriptors_offset =
        sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64);
    static constexpr std::size_t thunks_offset = 1024;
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

// Copies the image so that it ends right before a page nobody may read.
class GuardedCopy {
public:
    explicit GuardedCopy(const NamedImportImage& image) {
        constexpr std::size_t page_size = 4096;
        const std::size_t pages_size = (image.size() + page_size - 1) / page_size * page_size;
        pages_ = static_cast<unsigned char*>(
            VirtualAlloc(nullptr, pages_size + page_size, MEM_RESERVE, PAGE_NOACCESS));
        VirtualAlloc(pages_, pages_size, MEM_COMMIT, PAGE_READWRITE);
        base_ = pages_ + pages_size - image.size();
        std::memcpy(base_, image.base(), image.size());
    }
    ~GuardedCopy() { VirtualFree(pages_, 0, MEM_RELEASE); }
    GuardedCopy(const GuardedCopy&) = delete;
    GuardedCopy& operator=(const GuardedCopy&) = delete;

    const unsigned char* base() const { return base_; }

private:
    unsigned char* pages_;
    unsigned char* base_;
};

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

TEST(StaticCrt, NameTableOutsideTheImageIsSkipped) {
    NamedImportImage image(static_startup);
    // The second descriptor keeps the good table, so skipping only the first still finds the CRT.
    image.descriptor(1) = image.descriptor(0);
    for (const DWORD offset : {DWORD{offsetof(IMAGE_DOS_HEADER, e_lfanew)},
                               static_cast<DWORD>(image.size()), DWORD{0x7ffffff0}}) {
        image.descriptor(0).OriginalFirstThunk = offset;
        EXPECT_TRUE(links_static_crt(GuardedCopy(image).base())) << offset;
    }
}

TEST(StaticCrt, NameOutsideTheImageIsNotRead) {
    NamedImportImage image(with(static_startup, "HeapAlloc"));
    for (const std::uint64_t offset :
         {std::uint64_t{image.size() - 1}, std::uint64_t{image.size()}, INT64_MAX - 1ull}) {
        image.thunk(4).u1.AddressOfData = offset;
        EXPECT_FALSE(links_static_crt(GuardedCopy(image).base())) << offset;
    }
}

TEST(StaticCrt, NameWithoutATerminatorStopsAtTheEndOfTheImage) {
    NamedImportImage image(with(static_startup, "HeapAlloc"));
    const std::uint64_t name_offset = image.size() - 8;
    image.thunk(4).u1.AddressOfData = name_offset;
    image.thunk_at(name_offset).u1.AddressOfData = ~0ull;
    EXPECT_TRUE(links_static_crt(GuardedCopy(image).base()));
}

TEST(StaticCrt, NameTableWithoutAnEndStopsAtTheEndOfTheImage) {
    NamedImportImage image(static_startup);
    const std::size_t table_offset = image.size() - 2 * sizeof(IMAGE_THUNK_DATA64);
    image.descriptor(0).OriginalFirstThunk = static_cast<DWORD>(table_offset);
    image.thunk_at(table_offset).u1.Ordinal = ~0ull;
    image.thunk_at(table_offset + sizeof(IMAGE_THUNK_DATA64)).u1.Ordinal = ~0ull;
    EXPECT_FALSE(links_static_crt(GuardedCopy(image).base()));
}
