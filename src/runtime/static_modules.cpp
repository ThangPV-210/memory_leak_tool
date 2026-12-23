#include "runtime/static_modules.h"

#include <winternl.h>

#include <intrin.h>

#include <cstring>

#include "runtime/registry.h"

namespace mlt::runtime {

namespace {

constexpr std::size_t max_static_modules = 1024;
constexpr DWORD max_path_length = 1024;
constexpr std::string_view unknown_module = "<unknown module>";

StaticModule modules[max_static_modules];
std::atomic<std::size_t> module_count{0};
std::atomic<std::uint64_t> start_seq{0};

// The parts of ntdll's loader data that winternl.h leaves out.
struct LoaderData {
    ULONG length;
    BOOLEAN initialized;
    void* ss_handle;
    LIST_ENTRY load_order;
    LIST_ENTRY memory_order;
    LIST_ENTRY init_order;
};
struct LoaderEntry {
    LIST_ENTRY load_order;
    LIST_ENTRY memory_order;
    LIST_ENTRY init_order;
    void* base;
};

// The loader detaches DLLs in the reverse order of this list.
bool has_started(HMODULE module) {
    const auto* const loader =
        reinterpret_cast<const LoaderData*>(NtCurrentTeb()->ProcessEnvironmentBlock->Ldr);
    for (const LIST_ENTRY* link = loader->init_order.Flink; link != &loader->init_order;
         link = link->Flink) {
        if (CONTAINING_RECORD(link, LoaderEntry, init_order)->base == module) {
            return true;
        }
    }
    return false;
}

std::string_view copy_path(HMODULE module) {
    wchar_t path[max_path_length];
    DWORD path_length = GetModuleFileNameW(module, path, max_path_length);
    // A truncated path fills the buffer, ending in a null.
    if (path_length >= max_path_length) {
        path_length = max_path_length - 1;
    }
    char utf8[max_path_length * 3];
    const int length = path_length == 0
                           ? 0
                           : WideCharToMultiByte(CP_UTF8, 0, path, static_cast<int>(path_length),
                                                 utf8, sizeof(utf8), nullptr, nullptr);
    if (length <= 0) {
        return unknown_module;
    }
    const core::RawAllocator allocator = heap_allocator();
    const auto size = static_cast<std::size_t>(length);
    auto* const kept = static_cast<char*>(allocator.allocate(size, allocator.context));
    if (kept == nullptr) {
        return unknown_module;
    }
    std::memcpy(kept, utf8, size);
    return {kept, size};
}

}  // namespace

void add_static_module(HMODULE module, bool is_hooked) {
    const std::size_t index = module_count.load(std::memory_order_relaxed);
    if (index == max_static_modules) {
        return;
    }
    const auto* const base = reinterpret_cast<const unsigned char*>(module);
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    StaticModule& entry = modules[index];
    entry.base = reinterpret_cast<std::uintptr_t>(base);
    entry.size = headers->OptionalHeader.SizeOfImage;
    entry.path = copy_path(module);
    entry.is_exe = module == GetModuleHandleW(nullptr);
    entry.is_hooked = is_hooked;
    entry.outlives_mlt = !entry.is_exe && has_started(module);
    module_count.store(index + 1, std::memory_order_release);
}

std::size_t static_module_count() { return module_count.load(std::memory_order_acquire); }

StaticModule& static_module(std::size_t index) { return modules[index]; }

StaticModule* find_static_module(const void* address) {
    const std::size_t count = static_module_count();
    for (std::size_t index = 0; index < count; ++index) {
        if (reinterpret_cast<std::uintptr_t>(address) - modules[index].base < modules[index].size) {
            return &modules[index];
        }
    }
    return nullptr;
}

std::size_t unhooked_static_module_count() {
    std::size_t unhooked_count = 0;
    const std::size_t count = static_module_count();
    for (std::size_t index = 0; index < count; ++index) {
        unhooked_count += modules[index].is_hooked ? 0 : 1;
    }
    return unhooked_count;
}

bool is_static_dll_loaded() {
    const std::size_t count = static_module_count();
    for (std::size_t index = 0; index < count; ++index) {
        const StaticModule& entry = modules[index];
        HMODULE module = nullptr;
        if (entry.is_hooked && !entry.is_exe &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCWSTR>(entry.base), &module) &&
            reinterpret_cast<std::uintptr_t>(module) == entry.base) {
            return true;
        }
    }
    return false;
}

void mark_constructors_start() { start_seq = __rdtsc(); }

std::uint64_t constructors_start() { return start_seq; }

}  // namespace mlt::runtime
