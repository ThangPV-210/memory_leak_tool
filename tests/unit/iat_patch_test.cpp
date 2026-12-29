#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <vector>

#include "named_import_image.h"
#include "runtime/iat_patch.h"

using mlt::runtime::crt_hook_kind;
using mlt::runtime::CrtHook;
using mlt::runtime::has_unknown_heap_import;
using mlt::runtime::HookKind;
using mlt::runtime::HookTable;
using mlt::runtime::patch_image;
using mlt::runtime::PatchResult;
using mlt::runtime::PatchStatus;
using mlt::runtime::Replacement;
using mlt::runtime::SlotWriter;
using mlt::runtime::writable_protection;
using mlt::test::NamedImportImage;

namespace {

constexpr CrtHook all_crt_hooks[] = {
    CrtHook::malloc, CrtHook::calloc,         CrtHook::realloc,
    CrtHook::free,   CrtHook::aligned_malloc, CrtHook::aligned_free,
    CrtHook::msize,  CrtHook::free_dbg,       CrtHook::execute_onexit_table,
    CrtHook::exit,   CrtHook::process_end,
};
constexpr std::size_t crt_hook_count = std::size(all_crt_hooks);

// Distinct addresses standing in for CRT exports and their hooks.
char fake_exports[crt_hook_count];
char fake_hooks[crt_hook_count];
char unrelated_export;

void* export_of(CrtHook crt_hook) { return &fake_exports[static_cast<std::size_t>(crt_hook)]; }
void* hook_of(CrtHook crt_hook) { return &fake_hooks[static_cast<std::size_t>(crt_hook)]; }

bool is_hook(const void* value) {
    return value >= &fake_hooks[0] && value < &fake_hooks[crt_hook_count];
}

bool is_export(const void* value) {
    return value >= &fake_exports[0] && value < &fake_exports[crt_hook_count];
}

// Maps a written hook or export back to its CRT function.
CrtHook crt_hook_at(const void* value) {
    const char* base = is_hook(value) ? fake_hooks : fake_exports;
    return static_cast<CrtHook>(static_cast<const char*>(value) - base);
}

// Expected pass, stated here rather than taken from crt_hook_kind.
bool is_allocator(CrtHook crt_hook) {
    return crt_hook == CrtHook::malloc || crt_hook == CrtHook::calloc ||
           crt_hook == CrtHook::aligned_malloc;
}

std::vector<Replacement> crt_replacements() {
    std::vector<Replacement> replacements;
    for (const CrtHook crt_hook : all_crt_hooks) {
        replacements.push_back({export_of(crt_hook), hook_of(crt_hook), crt_hook_kind(crt_hook)});
    }
    return replacements;
}

std::vector<void*> exports_of(std::initializer_list<CrtHook> crt_hooks) {
    std::vector<void*> exports;
    for (const CrtHook crt_hook : crt_hooks) {
        exports.push_back(export_of(crt_hook));
    }
    return exports;
}

// PE64 image in a buffer: headers, one import descriptor and one IAT per imported DLL.
class FakeImage {
public:
    explicit FakeImage(const std::vector<std::vector<void*>>& dll_imports) {
        const std::size_t descriptors_offset =
            align(sizeof(IMAGE_DOS_HEADER) + sizeof(IMAGE_NT_HEADERS64));
        const std::size_t name_offset =
            align(descriptors_offset + (dll_imports.size() + 1) * sizeof(IMAGE_IMPORT_DESCRIPTOR));
        std::size_t iat_offset = align(name_offset + sizeof(dll_name));
        for (const std::vector<void*>& imports : dll_imports) {
            iat_offsets_.push_back(iat_offset);
            iat_offset += (imports.size() + 1) * sizeof(void*);
        }
        delay_offset_ = iat_offset;
        storage_.assign(
            align(iat_offset + 2 * sizeof(IMAGE_DELAYLOAD_DESCRIPTOR)) / sizeof(std::uint64_t), 0);

        auto* dos_header = at<IMAGE_DOS_HEADER>(0);
        dos_header->e_magic = IMAGE_DOS_SIGNATURE;
        dos_header->e_lfanew = static_cast<LONG>(sizeof(IMAGE_DOS_HEADER));
        auto* nt_headers = at<IMAGE_NT_HEADERS64>(sizeof(IMAGE_DOS_HEADER));
        nt_headers->Signature = IMAGE_NT_SIGNATURE;
        nt_headers->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
        nt_headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress =
            static_cast<DWORD>(descriptors_offset);
        std::memcpy(base() + name_offset, dll_name, sizeof(dll_name));

        for (std::size_t dll = 0; dll < dll_imports.size(); ++dll) {
            auto* descriptor = at<IMAGE_IMPORT_DESCRIPTOR>(descriptors_offset +
                                                           dll * sizeof(IMAGE_IMPORT_DESCRIPTOR));
            descriptor->Name = static_cast<DWORD>(name_offset);
            descriptor->FirstThunk = static_cast<DWORD>(iat_offsets_[dll]);
            for (std::size_t index = 0; index < dll_imports[dll].size(); ++index) {
                *slot(dll, index) = dll_imports[dll][index];
            }
        }
    }

    unsigned char* base() { return reinterpret_cast<unsigned char*>(storage_.data()); }

    IMAGE_DELAYLOAD_DESCRIPTOR& delay_descriptor(std::size_t index) {
        return at<IMAGE_DELAYLOAD_DESCRIPTOR>(delay_offset_)[index];
    }

    IMAGE_OPTIONAL_HEADER64& header() {
        return at<IMAGE_NT_HEADERS64>(sizeof(IMAGE_DOS_HEADER))->OptionalHeader;
    }

    std::size_t size() const { return storage_.size() * sizeof(std::uint64_t); }

    // Turns the last DLL into one that is delay-loaded.
    void delay_last_dll() {
        auto* nt_headers = at<IMAGE_NT_HEADERS64>(sizeof(IMAGE_DOS_HEADER));
        nt_headers->OptionalHeader.SizeOfImage =
            static_cast<DWORD>(storage_.size() * sizeof(std::uint64_t));
        const std::size_t descriptors_offset =
            nt_headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
        auto* imports = at<IMAGE_IMPORT_DESCRIPTOR>(descriptors_offset);
        auto* delayed = at<IMAGE_DELAYLOAD_DESCRIPTOR>(delay_offset_);
        const std::size_t last = iat_offsets_.size() - 1;
        delayed->Attributes.RvaBased = 1;
        delayed->DllNameRVA = imports[last].Name;
        delayed->ImportAddressTableRVA = imports[last].FirstThunk;
        imports[last] = {};
        nt_headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT]
            .VirtualAddress = static_cast<DWORD>(delay_offset_);
    }

    void** slot(std::size_t dll, std::size_t index) {
        return at<void*>(iat_offsets_[dll] + index * sizeof(void*));
    }

private:
    static constexpr char dll_name[] = "fake.dll";

    static std::size_t align(std::size_t offset) {
        return (offset + sizeof(std::uint64_t) - 1) & ~(sizeof(std::uint64_t) - 1);
    }

    template <class Header>
    Header* at(std::size_t offset) {
        return reinterpret_cast<Header*>(base() + offset);
    }

    std::vector<std::uint64_t> storage_;
    std::vector<std::size_t> iat_offsets_;
    std::size_t delay_offset_ = 0;
};

// Writes like the runtime, records each write, and fails the write numbered fail_at.
class RecordingWriter {
public:
    explicit RecordingWriter(std::size_t fail_at = 0) : fail_at_(fail_at) {}

    SlotWriter slot_writer() { return {&RecordingWriter::write, this}; }

    // Values of the successful writes, in order.
    const std::vector<void*>& written_values() const { return written_values_; }

private:
    static bool write(void** slot, void* value, void* context) {
        auto& writer = *static_cast<RecordingWriter*>(context);
        if (++writer.attempt_count_ == writer.fail_at_) {
            return false;
        }
        *slot = value;
        writer.written_values_.push_back(value);
        return true;
    }

    std::size_t fail_at_;
    std::size_t attempt_count_ = 0;
    std::vector<void*> written_values_;
};

PatchResult patch(FakeImage& image, RecordingWriter& writer) {
    const std::vector<Replacement> replacements = crt_replacements();
    return patch_image(image.base(), {replacements.data(), replacements.size(), true},
                       writer.slot_writer());
}

// True when every write in the group comes before every write outside it.
bool group_comes_first(const std::vector<void*>& written_values, bool (*in_group)(CrtHook)) {
    bool left_group = false;
    for (const void* value : written_values) {
        const bool in_target_group = in_group(crt_hook_at(value));
        if (in_target_group && left_group) {
            return false;
        }
        left_group = left_group || !in_target_group;
    }
    return true;
}

bool is_not_allocator(CrtHook crt_hook) { return !is_allocator(crt_hook); }

// Allocators sit first in the IAT, so slot order alone would write them first.
std::vector<std::vector<void*>> two_dll_imports() {
    std::vector<void*> crt_imports =
        exports_of({CrtHook::malloc, CrtHook::calloc, CrtHook::aligned_malloc, CrtHook::realloc,
                    CrtHook::free, CrtHook::aligned_free, CrtHook::free_dbg, CrtHook::msize,
                    CrtHook::execute_onexit_table, CrtHook::exit, CrtHook::process_end});
    crt_imports.insert(crt_imports.begin() + 2, &unrelated_export);
    return {crt_imports, {&unrelated_export, export_of(CrtHook::malloc), export_of(CrtHook::free)}};
}

constexpr std::size_t two_dll_crt_slot_count = crt_hook_count + 2;

std::size_t count_slots_holding(FakeImage& image, const std::vector<std::vector<void*>>& imports,
                                bool (*matches)(const void*)) {
    std::size_t count = 0;
    for (std::size_t dll = 0; dll < imports.size(); ++dll) {
        for (std::size_t index = 0; index < imports[dll].size(); ++index) {
            count += matches(*image.slot(dll, index)) ? 1 : 0;
        }
    }
    return count;
}

void expect_unchanged(FakeImage& image, const std::vector<std::vector<void*>>& imports) {
    for (std::size_t dll = 0; dll < imports.size(); ++dll) {
        for (std::size_t index = 0; index < imports[dll].size(); ++index) {
            EXPECT_EQ(*image.slot(dll, index), imports[dll][index])
                << "dll " << dll << " slot " << index;
        }
    }
}

}  // namespace

TEST(IatPatch, PatchesEveryCrtSlotAndLeavesOtherImports) {
    const std::vector<std::vector<void*>> imports = two_dll_imports();
    FakeImage image(imports);
    RecordingWriter writer;
    const PatchResult result = patch(image, writer);
    EXPECT_EQ(result.status, PatchStatus::patched);
    EXPECT_EQ(result.slot_count, two_dll_crt_slot_count);
    // Onexit, exit and process_end are left out of the heap count.
    EXPECT_EQ(result.heap_slot_count, two_dll_crt_slot_count - 3);
    EXPECT_TRUE(result.imports_onexit);
    for (std::size_t dll = 0; dll < imports.size(); ++dll) {
        for (std::size_t index = 0; index < imports[dll].size(); ++index) {
            const void* original = imports[dll][index];
            const void* expected = is_export(original) ? hook_of(crt_hook_at(original)) : original;
            EXPECT_EQ(*image.slot(dll, index), expected) << "dll " << dll << " slot " << index;
        }
    }
    EXPECT_EQ(writer.written_values().size(), two_dll_crt_slot_count);
}

TEST(IatPatch, WritesEveryOtherHookBeforeAnyAllocator) {
    FakeImage image(two_dll_imports());
    RecordingWriter writer;
    ASSERT_EQ(patch(image, writer).status, PatchStatus::patched);
    EXPECT_TRUE(group_comes_first(writer.written_values(), &is_not_allocator));
}

TEST(IatPatch, PatchesReallocWithTheFrees) {
    FakeImage image({exports_of({CrtHook::malloc, CrtHook::realloc})});
    RecordingWriter writer;
    ASSERT_EQ(patch(image, writer).status, PatchStatus::patched);
    const std::vector<void*> expected_writes = {hook_of(CrtHook::realloc),
                                                hook_of(CrtHook::malloc)};
    EXPECT_EQ(writer.written_values(), expected_writes);
}

TEST(IatPatch, FailedWriteRestoresEverySlot) {
    const std::vector<std::vector<void*>> imports = two_dll_imports();
    for (std::size_t fail_at = 1; fail_at <= two_dll_crt_slot_count; ++fail_at) {
        SCOPED_TRACE(fail_at);
        FakeImage image(imports);
        RecordingWriter writer(fail_at);
        const PatchResult result = patch(image, writer);
        EXPECT_EQ(result.status, PatchStatus::write_failed);
        expect_unchanged(image, imports);
        EXPECT_EQ(count_slots_holding(image, imports, &is_hook), 0u);
    }
}

TEST(IatPatch, RollbackRestoresAllocatorsFirst) {
    FakeImage image(two_dll_imports());
    // The last write is an allocator, so every other slot is already hooked.
    RecordingWriter writer(two_dll_crt_slot_count);
    ASSERT_EQ(patch(image, writer).status, PatchStatus::write_failed);
    std::vector<void*> restored_values;
    for (void* value : writer.written_values()) {
        if (is_export(value)) {
            restored_values.push_back(value);
        }
    }
    EXPECT_EQ(restored_values.size(), two_dll_crt_slot_count - 1);
    EXPECT_TRUE(group_comes_first(restored_values, &is_allocator));
}

// The number of patched slots used to be limited to 1024.
TEST(IatPatch, PatchesImageWithMoreThan1024Slots) {
    constexpr std::size_t import_count = 3000;
    const std::vector<std::vector<void*>> imports = {
        std::vector<void*>(import_count, export_of(CrtHook::free))};
    FakeImage image(imports);
    RecordingWriter writer;
    const PatchResult result = patch(image, writer);
    EXPECT_EQ(result.status, PatchStatus::patched);
    EXPECT_EQ(result.slot_count, import_count);
    for (std::size_t index = 0; index < import_count; ++index) {
        ASSERT_EQ(*image.slot(0, index), hook_of(CrtHook::free));
    }
}

TEST(IatPatch, LeavesImageWithoutCrtImports) {
    const std::vector<std::vector<void*>> imports = {{&unrelated_export}};
    FakeImage image(imports);
    RecordingWriter writer;
    const PatchResult result = patch(image, writer);
    EXPECT_EQ(result.status, PatchStatus::nothing_to_patch);
    EXPECT_EQ(result.slot_count, 0u);
    EXPECT_TRUE(writer.written_values().empty());
    expect_unchanged(image, imports);
}

TEST(IatPatch, LeavesBufferWithoutPeHeaders) {
    alignas(IMAGE_DOS_HEADER) unsigned char not_an_image[sizeof(IMAGE_DOS_HEADER)] = {};
    const std::vector<Replacement> replacements = crt_replacements();
    RecordingWriter writer;
    const PatchResult result = patch_image(
        not_an_image, {replacements.data(), replacements.size(), true}, writer.slot_writer());
    EXPECT_EQ(result.status, PatchStatus::nothing_to_patch);
    EXPECT_TRUE(writer.written_values().empty());
}

TEST(IatPatch, ExitOnlyImageHasNoHeapSlots) {
    FakeImage image({exports_of({CrtHook::exit, CrtHook::process_end})});
    RecordingWriter writer;
    const PatchResult result = patch(image, writer);
    EXPECT_EQ(result.status, PatchStatus::patched);
    EXPECT_EQ(result.slot_count, 2u);
    EXPECT_EQ(result.heap_slot_count, 0u);
    EXPECT_FALSE(result.imports_onexit);
}

TEST(IatPatch, PatchesHeapApiReleasesBeforeHeapAlloc) {
    char heap_exports[2];
    char heap_hooks[2];
    const Replacement heap_replacements[] = {
        {&heap_exports[0], &heap_hooks[0], HookKind::heap_api_release},
        {&heap_exports[1], &heap_hooks[1], HookKind::heap_api_allocate},
    };
    FakeImage image({{&heap_exports[1], &heap_exports[0]}});
    RecordingWriter writer;
    const PatchResult result =
        patch_image(image.base(), {heap_replacements, 2, true}, writer.slot_writer());
    EXPECT_EQ(result.status, PatchStatus::patched);
    EXPECT_EQ(result.slot_count, 2u);
    // A module with only release hooks tracks nothing, so banners must not count it.
    EXPECT_EQ(result.heap_slot_count, 1u);
    const std::vector<void*> expected_writes = {&heap_hooks[0], &heap_hooks[1]};
    EXPECT_EQ(writer.written_values(), expected_writes);
}

TEST(IatPatch, PatchesDelayLoadSlotsThatAreFilledIn) {
    FakeImage image({exports_of({CrtHook::malloc}), {export_of(CrtHook::free), &unrelated_export}});
    image.delay_last_dll();
    RecordingWriter writer;
    const PatchResult result = patch(image, writer);
    EXPECT_EQ(result.status, PatchStatus::patched);
    EXPECT_EQ(result.slot_count, 2u);
    EXPECT_EQ(*image.slot(0, 0), hook_of(CrtHook::malloc));
    EXPECT_EQ(*image.slot(1, 0), hook_of(CrtHook::free));
    EXPECT_EQ(*image.slot(1, 1), &unrelated_export);
}

// Windows loads such a DLL, as only the DLL itself reads the table.
TEST(IatPatch, SkipsDelayLoadTablesThatLeaveTheImage) {
    constexpr DWORD far_offset = 0x7ffff000;
    using Damage = void (*)(FakeImage&);
    constexpr Damage damages[] = {
        [](FakeImage& image) {
            image.header().DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress =
                far_offset;
        },
        [](FakeImage& image) { image.delay_descriptor(0).ImportAddressTableRVA = far_offset; },
        [](FakeImage& image) { image.delay_descriptor(0).DllNameRVA = far_offset; },
        // Its last slot would be half outside.
        [](FakeImage& image) {
            image.delay_descriptor(0).ImportAddressTableRVA = static_cast<DWORD>(image.size() - 4);
        },
        [](FakeImage& image) {
            image.delay_descriptor(1) = image.delay_descriptor(0);
            image.delay_descriptor(1).ImportAddressTableRVA = far_offset;
        },
        // No empty descriptor before the end of the image.
        [](FakeImage& image) { image.delay_descriptor(1) = image.delay_descriptor(0); },
        // No empty slot before the end of the image.
        [](FakeImage& image) {
            const std::size_t last_slot = image.size() - sizeof(void*);
            std::memset(image.base() + last_slot, 1, sizeof(void*));
            image.delay_descriptor(0).ImportAddressTableRVA = static_cast<DWORD>(last_slot);
        },
    };
    for (const Damage& damage : damages) {
        FakeImage image(
            {exports_of({CrtHook::malloc}), {export_of(CrtHook::free), &unrelated_export}});
        image.delay_last_dll();
        damage(image);
        RecordingWriter writer;
        const PatchResult result = patch(image, writer);
        const std::ptrdiff_t damage_index = &damage - damages;
        EXPECT_EQ(result.status, PatchStatus::patched) << damage_index;
        EXPECT_EQ(result.slot_count, 1u) << damage_index;
        EXPECT_EQ(*image.slot(0, 0), hook_of(CrtHook::malloc)) << damage_index;
        EXPECT_EQ(*image.slot(1, 0), export_of(CrtHook::free)) << damage_index;
    }
}

TEST(IatPatch, PicksTheGetProcAddressHookOfTheTable) {
    char get_proc_address;
    char full_hook;
    char release_hook;
    const Replacement replacements[] = {
        {&get_proc_address, &full_hook, HookKind::get_proc_address},
        {&get_proc_address, &release_hook, HookKind::get_proc_address_releases},
    };
    for (const bool hooks_heap_alloc : {true, false}) {
        FakeImage image({{&get_proc_address}});
        RecordingWriter writer;
        const PatchResult result =
            patch_image(image.base(), {replacements, 2, hooks_heap_alloc}, writer.slot_writer());
        EXPECT_EQ(result.slot_count, 1u);
        // Looking functions up is no proof that the module uses the shared CRT.
        EXPECT_EQ(result.heap_slot_count, 0u);
        EXPECT_EQ(*image.slot(0, 0), hooks_heap_alloc ? &full_hook : &release_hook);
    }
}

TEST(IatPatch, LeavesHeapAllocWithoutItsHook) {
    char heap_exports[2];
    char heap_hooks[2];
    const Replacement heap_replacements[] = {
        {&heap_exports[0], &heap_hooks[0], HookKind::heap_api_release},
        {&heap_exports[1], &heap_hooks[1], HookKind::heap_api_allocate},
    };
    FakeImage image({{&heap_exports[1], &heap_exports[0]}});
    RecordingWriter writer;
    const PatchResult result =
        patch_image(image.base(), {heap_replacements, 2, false, false}, writer.slot_writer());
    EXPECT_EQ(result.slot_count, 1u);
    EXPECT_EQ(*image.slot(0, 0), &heap_exports[1]);
    EXPECT_EQ(*image.slot(0, 1), &heap_hooks[0]);
}

// The loader promises no order between filling in the imports and telling mlt about the DLL.
TEST(IatPatch, FindsHeapImportsTheLoaderHasNotFilledIn) {
    const std::vector<Replacement> replacements = crt_replacements();
    const HookTable table{replacements.data(), replacements.size(), false, false};
    NamedImportImage image({"malloc", "puts", "free", ""});
    image.set_dll("api-ms-win-crt-heap-l1-1-0.dll");
    image.slot(0) = export_of(CrtHook::malloc);
    image.slot(1) = &unrelated_export;
    image.slot(2) = hook_of(CrtHook::free);
    image.slot(3) = &unrelated_export;
    EXPECT_FALSE(has_unknown_heap_import(image.base(), table));
    // An unfilled slot still holds the offset of the name.
    image.slot(0) = reinterpret_cast<const void*>(std::uintptr_t{0x1234});
    EXPECT_TRUE(has_unknown_heap_import(image.base(), table));
    image.set_dll("UCRTBASED.dll");
    EXPECT_TRUE(has_unknown_heap_import(image.base(), table));
    NamedImportImage wrappers({"_o_free", "_o_puts"});
    wrappers.set_dll("api-ms-win-crt-private-l1-1-0.dll");
    wrappers.slot(0) = hook_of(CrtHook::free);
    wrappers.slot(1) = &unrelated_export;
    EXPECT_FALSE(has_unknown_heap_import(wrappers.base(), table));
    wrappers.slot(0) = &unrelated_export;
    EXPECT_TRUE(has_unknown_heap_import(wrappers.base(), table));
    // mlt does not track these CRTs, and the README says so.
    image.set_dll("msvcrt.dll");
    EXPECT_FALSE(has_unknown_heap_import(image.base(), table));
}

TEST(IatPatch, KnowsHeapAllocOfModulesWithoutItsHook) {
    char heap_exports[2];
    char heap_hooks[2];
    const Replacement heap_replacements[] = {
        {&heap_exports[0], &heap_hooks[0], HookKind::heap_api_release},
        {&heap_exports[1], &heap_hooks[1], HookKind::heap_api_allocate},
    };
    const HookTable table{heap_replacements, 2, false, false};
    NamedImportImage image({"HeapFree", "HeapAlloc"});
    image.set_dll("KERNEL32.dll");
    image.slot(0) = &heap_hooks[0];
    image.slot(1) = &heap_exports[1];
    EXPECT_FALSE(has_unknown_heap_import(image.base(), table));
    image.slot(0) = &unrelated_export;
    EXPECT_TRUE(has_unknown_heap_import(image.base(), table));
}

TEST(IatPatch, HooksTheClosingCrtOnlyWhereItBelongs) {
    char exports[2];
    char hooks[2];
    const Replacement closing_replacements[] = {
        {&exports[0], &hooks[0], HookKind::closing_crt},
        {&exports[1], &hooks[1], HookKind::closing_exe_crt},
    };
    const auto count_slots = [&](bool hooks_heap_alloc, bool is_exe) {
        FakeImage image({{&exports[0], &exports[1]}});
        RecordingWriter writer;
        const PatchResult result =
            patch_image(image.base(), {closing_replacements, 2, hooks_heap_alloc, is_exe},
                        writer.slot_writer());
        EXPECT_EQ(result.heap_slot_count, 0u);
        return result.slot_count;
    };
    EXPECT_EQ(count_slots(true, true), 2u);
    EXPECT_EQ(count_slots(true, false), 1u);
    EXPECT_EQ(count_slots(false, true), 0u);
}

TEST(IatPatch, WritableProtectionKeepsExecute) {
    EXPECT_EQ(writable_protection(PAGE_EXECUTE), static_cast<DWORD>(PAGE_EXECUTE_READWRITE));
    EXPECT_EQ(writable_protection(PAGE_EXECUTE_READ), static_cast<DWORD>(PAGE_EXECUTE_READWRITE));
    EXPECT_EQ(writable_protection(PAGE_EXECUTE_WRITECOPY),
              static_cast<DWORD>(PAGE_EXECUTE_READWRITE));
    EXPECT_EQ(writable_protection(PAGE_EXECUTE_READ | PAGE_GUARD),
              static_cast<DWORD>(PAGE_EXECUTE_READWRITE));
}

TEST(IatPatch, WritableProtectionWithoutExecute) {
    EXPECT_EQ(writable_protection(PAGE_READONLY), static_cast<DWORD>(PAGE_READWRITE));
    EXPECT_EQ(writable_protection(PAGE_WRITECOPY), static_cast<DWORD>(PAGE_READWRITE));
}
