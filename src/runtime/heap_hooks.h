#pragma once

#include <cstddef>

#include "runtime/iat_patch.h"

namespace mlt::runtime {

// Every address the four functions can have in an import table, once per providing module.
constexpr std::size_t heap_provider_count = 3;
constexpr std::size_t hooks_per_heap_provider = 4;
constexpr std::size_t max_heap_replacements = heap_provider_count * hooks_per_heap_provider;

// Fills in the hooks of HeapAlloc, HeapReAlloc, HeapFree and HeapDestroy; returns their count.
std::size_t resolve_heap_hooks(Replacement (&out)[max_heap_replacements]);

constexpr std::size_t max_heap_record_drops = heap_provider_count * (hooks_per_heap_provider - 1);
// Hooks for Windows DLLs, which only keep the records right; call after resolve_heap_hooks.
std::size_t resolve_heap_record_drops(Replacement (&out)[max_heap_record_drops]);

}  // namespace mlt::runtime
