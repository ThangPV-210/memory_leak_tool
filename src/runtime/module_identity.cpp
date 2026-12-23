#include "runtime/module_identity.h"

#include <windows.h>

#include <cstring>

namespace mlt::runtime {

namespace {

// Heads the CodeView entry of the debug directory; the GUID follows the signature.
constexpr DWORD pdb_signature = 0x53445352;

struct PdbInfo {
    DWORD signature;
    unsigned char guid[16];
};

bool fits(const IMAGE_OPTIONAL_HEADER64& header, DWORD offset, std::size_t size) {
    return offset != 0 && offset < header.SizeOfImage && header.SizeOfImage - offset >= size;
}

}  // namespace

core::ModuleIdentity read_module_identity(const unsigned char* base) {
    core::ModuleIdentity identity{reinterpret_cast<std::uintptr_t>(base), 0, 0, {}};
    const auto* const dos_header = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos_header->e_magic != IMAGE_DOS_SIGNATURE) {
        return identity;
    }
    const auto* const nt_headers =
        reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos_header->e_lfanew);
    const IMAGE_OPTIONAL_HEADER64& header = nt_headers->OptionalHeader;
    if (nt_headers->Signature != IMAGE_NT_SIGNATURE ||
        header.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
        return identity;
    }
    identity.size = header.SizeOfImage;
    identity.time_stamp = nt_headers->FileHeader.TimeDateStamp;
    const IMAGE_DATA_DIRECTORY& debug = header.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG];
    if (!fits(header, debug.VirtualAddress, debug.Size)) {
        return identity;
    }
    const auto* const entries =
        reinterpret_cast<const IMAGE_DEBUG_DIRECTORY*>(base + debug.VirtualAddress);
    for (std::size_t index = 0; index < debug.Size / sizeof(IMAGE_DEBUG_DIRECTORY); ++index) {
        const IMAGE_DEBUG_DIRECTORY& entry = entries[index];
        if (entry.Type != IMAGE_DEBUG_TYPE_CODEVIEW ||
            !fits(header, entry.AddressOfRawData, sizeof(PdbInfo))) {
            continue;
        }
        const auto* const pdb = reinterpret_cast<const PdbInfo*>(base + entry.AddressOfRawData);
        if (pdb->signature == pdb_signature) {
            std::memcpy(identity.pdb_guid, pdb->guid, sizeof(identity.pdb_guid));
        }
    }
    return identity;
}

}  // namespace mlt::runtime
