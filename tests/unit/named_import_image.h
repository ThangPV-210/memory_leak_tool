#pragma once

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace mlt::test {

// PE64 image in a buffer that imports the names from one DLL; an empty name is an ordinal import.
class NamedImportImage {
public:
    explicit NamedImportImage(const std::vector<std::string>& names, bool keeps_names = true) {
        slots_offset_ = thunks_offset + (names.size() + 1) * sizeof(std::uint64_t);
        const std::size_t names_offset = slots_offset_ + (names.size() + 1) * sizeof(std::uint64_t);
        storage_.assign(names_offset / sizeof(std::uint64_t) + (names.size() + 1) * name_slot_words,
                        0);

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
        dll_name_offset_ = names_offset + names.size() * name_slot_words * sizeof(std::uint64_t);
        descriptor->Name = static_cast<DWORD>(dll_name_offset_);
        descriptor->FirstThunk = static_cast<DWORD>(slots_offset_);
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

    // Holds up to 63 characters.
    void set_dll(const std::string& name) {
        std::memcpy(at<char>(dll_name_offset_), name.c_str(), name.size() + 1);
    }

    const void*& slot(std::size_t index) {
        return *at<const void*>(slots_offset_ + index * sizeof(void*));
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
    std::size_t slots_offset_ = 0;
    std::size_t dll_name_offset_ = 0;
};

}  // namespace mlt::test
