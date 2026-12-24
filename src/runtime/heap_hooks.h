#pragma once

#include <cstddef>

#include "runtime/iat_patch.h"

namespace mlt::runtime {

// Every address the four functions can have in an import table, once per providing module.
constexpr std::size_t heap_provider_count = 3;
constexpr std::size_t hooks_per_heap_provider = 4;
constexpr std::size_t max_heap_replacements = heap_provider_count * hooks_per_heap_provider;

enum class GateMode {
    // Holds other threads than the exiting one, so none is killed inside the shared CRT.
    hold,
    // Lets them through and logs what they free. The static CRT calls the heap while it owns its
    // locks, and the exiting thread would wait for a held thread that owns one.
    pass,
};

// Fills in the hooks of HeapAlloc, HeapReAlloc, HeapFree and HeapDestroy; returns their count.
// The HeapAlloc hooks come last, so a module can be given only the first release_count ones.
std::size_t resolve_heap_hooks(Replacement (&out)[max_heap_replacements],
                               std::size_t& release_count, GateMode mode);

constexpr std::size_t max_closing_crt_hooks = 8;
// Extra hooks for modules with a static CRT, whose debug build drops its heap and locks at exit.
// The first dll_count are for every such module, the rest only for the exe.
std::size_t resolve_closing_crt_hooks(Replacement (&out)[max_closing_crt_hooks],
                                      std::size_t& dll_count);

constexpr std::size_t max_heap_record_drops = heap_provider_count * (hooks_per_heap_provider - 1);
// Hooks for Windows DLLs, which only keep the records right; call after resolve_heap_hooks.
std::size_t resolve_heap_record_drops(Replacement (&out)[max_heap_record_drops]);

}  // namespace mlt::runtime
