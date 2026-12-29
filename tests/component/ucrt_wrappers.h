#pragma once

#include <crtdbg.h>
#include <malloc.h>

#include <cstdlib>
#include <cwchar>

// Included before the first line of a source, whose heap calls then go to the wrappers that Windows
// DLLs import.
#define UCRT_WRAPPER extern "C" __declspec(dllimport)

UCRT_WRAPPER void* __cdecl _o_malloc(std::size_t size);
UCRT_WRAPPER void __cdecl _o_free(void* block);
UCRT_WRAPPER void* __cdecl _o_realloc(void* block, std::size_t size);
UCRT_WRAPPER void* __cdecl _o__recalloc(void* block, std::size_t count, std::size_t size);
UCRT_WRAPPER void* __cdecl _o__expand(void* block, std::size_t size);
UCRT_WRAPPER void __cdecl _o__aligned_free(void* block);
UCRT_WRAPPER void* __cdecl _o__aligned_realloc(void* block, std::size_t size,
                                               std::size_t alignment);
UCRT_WRAPPER void* __cdecl _o__aligned_recalloc(void* block, std::size_t count, std::size_t size,
                                                std::size_t alignment);
UCRT_WRAPPER void* __cdecl _o__aligned_offset_realloc(void* block, std::size_t size,
                                                      std::size_t alignment, std::size_t offset);
UCRT_WRAPPER void* __cdecl _o__aligned_offset_recalloc(void* block, std::size_t count,
                                                       std::size_t size, std::size_t alignment,
                                                       std::size_t offset);
UCRT_WRAPPER void __cdecl _o__free_base(void* block);
UCRT_WRAPPER void* __cdecl _o__realloc_base(void* block, std::size_t size);

namespace std {
using ::_o_free;
using ::_o_malloc;
using ::_o_realloc;
}  // namespace std

#undef _free_dbg
#undef _realloc_dbg
#define malloc _o_malloc
#define free _o_free
#define realloc _o_realloc
#define _recalloc _o__recalloc
#define _expand _o__expand
#define _aligned_free _o__aligned_free
#define _aligned_realloc _o__aligned_realloc
#define _aligned_recalloc _o__aligned_recalloc
#define _aligned_offset_realloc _o__aligned_offset_realloc
#define _aligned_offset_recalloc _o__aligned_offset_recalloc
// The _dbg functions have no wrappers, so their calls test the _base ones. Those of the debug CRT
// take another address than free does.
#ifdef _DEBUG
#define _free_dbg(block, block_type) _o_free(block)
#define _realloc_dbg(block, size, block_type, file, line) _o_realloc(block, size)
#else
#define _free_dbg(block, block_type) _o__free_base(block)
#define _realloc_dbg(block, size, block_type, file, line) _o__realloc_base(block, size)
#endif
