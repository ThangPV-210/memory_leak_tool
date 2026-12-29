#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <new>
#include <string_view>
#include <vector>

#include "refuse_patching.h"
#include "scenario.h"

namespace {

constexpr std::align_val_t widest{64};
// With this many blocks of a size, the heap keeps slots for it and refills the freed ones.
constexpr std::size_t warm_up_count = 64;
constexpr std::size_t max_block_count = 100'000;

// A destructor makes new[] store the element count in front of the array.
struct Handle {
    int id = 0;
    ~Handle() { id = -1; }
};

struct alignas(32) WideHandle {
    unsigned char bytes[32] = {};
    ~WideHandle() { bytes[0] = 1; }
};

using AllocateFn = void* (*)();
using ReleaseFn = void (*)(void*);

bool unloads_plugin = false;
int release_count = 0;

template <class Function>
Function find_export(HMODULE plugin, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(plugin, name));
}

// The plugin frees this program's block, then hands out its address again for this program to free.
void pass_through_plugin(const char* what, AllocateFn allocate_here, const char* plugin_free,
                         const char* plugin_allocate, std::size_t offset, ReleaseFn release_here) {
    const HMODULE plugin = LoadLibraryW(L"late_plugin.dll");
    const auto free_there = find_export<ReleaseFn>(plugin, plugin_free);
    const auto allocate_there = find_export<AllocateFn>(plugin, plugin_allocate);
    if (free_there == nullptr || allocate_there == nullptr) {
        mlt::test::check(false, "plugin loads");
        return;
    }
    std::vector<void*> blocks;
    blocks.reserve(max_block_count);
    while (blocks.size() < warm_up_count) {
        blocks.push_back(allocate_there());
    }
    // Only one block goes stale, so the report does not depend on how soon its address returns.
    void* const stale = allocate_here();
    free_there(stale);
    void* const expected = static_cast<unsigned char*>(stale) + offset;
    while (blocks.back() != expected && blocks.size() < max_block_count) {
        blocks.push_back(allocate_there());
    }
    mlt::test::check(blocks.back() == expected, what);
    find_export<void (*)()>(plugin, "late_leak")();
    if (unloads_plugin) {
        FreeLibrary(plugin);
        mlt::test::check(GetModuleHandleW(L"late_plugin.dll") == nullptr, "plugin unloads");
    }
    for (void* const block : blocks) {
        release_here(block);
    }
}

// Work after the call keeps it from becoming a tail call, which mlt would not blame on this exe.
void* allocate_with_malloc() {
    void* const block = std::malloc(24);
    mlt::test::keep(block);
    return block;
}

// Returns the start of an array whose first element lies where a wider block can start.
void* allocate_wide_array() {
    std::vector<WideHandle*> rejected;
    auto* elements = new WideHandle[2];
    while (reinterpret_cast<std::uintptr_t>(elements) % static_cast<std::size_t>(widest) != 0) {
        rejected.push_back(elements);
        elements = new WideHandle[2];
    }
    for (WideHandle* const array : rejected) {
        delete[] array;
    }
    return reinterpret_cast<unsigned char*>(elements) - sizeof(WideHandle);
}

void release_with_free(void* block) {
    std::free(block);
    ++release_count;
}

}  // namespace

// Every free of a plugin block is valid. The calls after that are wrong, but the last of them is
// only certain when the plugin has hooks.
int main(int argument_count, char** arguments) {
    for (int index = 1; index < argument_count; ++index) {
        const std::string_view argument = arguments[index];
        unloads_plugin = unloads_plugin || argument == "unload";
        if (argument == "unhooked") {
            mlt::test::check(mlt::test::refuse_patching(), "patching is refused");
        }
    }
    const auto allocate_scalar = [] { return ::operator new(24); };
    const auto allocate_array = [] { return ::operator new[](24); };
    const auto release_scalar = [](void* block) { ::operator delete(block); };
    const auto release_array = [](void* block) { ::operator delete[](block); };
    pass_through_plugin("new, then free", allocate_scalar, "late_free", "late_malloc", 0,
                        &release_with_free);
    pass_through_plugin("malloc, then delete", &allocate_with_malloc, "late_free", "late_new", 0,
                        release_scalar);
    pass_through_plugin("new, then delete[]", allocate_scalar, "late_free", "late_new_array", 0,
                        release_array);
    pass_through_plugin("new[], then delete", allocate_array, "late_free", "late_new", 0,
                        release_scalar);
    // Later it could take the address of the old array below, and mlt would drop that record.
    void* const aligned_block = _aligned_malloc(48, 64);
    // The count of the old array survives below the new block, which starts at its first element.
    pass_through_plugin("aligned new[] with a cookie, then aligned delete[]", &allocate_wide_array,
                        "late_aligned_delete", "late_aligned_new_array", sizeof(WideHandle),
                        [](void* block) { ::operator delete[](block, widest); });

    // No block starts at the first element, so this is wrong however old the record is.
    mlt::test::keep(new Handle[3]);
    delete static_cast<Handle*>(mlt::test::kept_block);

    mlt::test::keep(aligned_block);
    std::free(mlt::test::kept_block);
    mlt::test::keep(std::malloc(48));
    std::free(mlt::test::kept_block);
    std::free(mlt::test::kept_block);
    int local = 0;
    mlt::test::keep(&local);
    std::free(mlt::test::kept_block);
    mlt::test::keep(::operator new(52));
    std::free(mlt::test::kept_block);
    mlt_report();
    return mlt::test::finish();
}
