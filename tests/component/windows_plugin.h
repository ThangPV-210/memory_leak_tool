#pragma once

#include <windows.h>

#include <cstddef>

#define WINDOWS_PLUGIN_IMPORT extern "C" __declspec(dllimport)

// A DLL that mlt takes for one of Windows' own.
WINDOWS_PLUGIN_IMPORT void* windows_malloc(std::size_t size);
WINDOWS_PLUGIN_IMPORT void windows_free(void* block);
WINDOWS_PLUGIN_IMPORT void windows_aligned_free(void* block);
WINDOWS_PLUGIN_IMPORT void windows_free_dbg(void* block);
WINDOWS_PLUGIN_IMPORT void* windows_realloc(void* block, std::size_t size);
WINDOWS_PLUGIN_IMPORT void* windows_recalloc(void* block, std::size_t count, std::size_t size);
WINDOWS_PLUGIN_IMPORT void* windows_expand(void* block, std::size_t size);
WINDOWS_PLUGIN_IMPORT void* windows_aligned_realloc(void* block, std::size_t size,
                                                    std::size_t alignment);
WINDOWS_PLUGIN_IMPORT void* windows_aligned_recalloc(void* block, std::size_t count,
                                                     std::size_t size, std::size_t alignment);
WINDOWS_PLUGIN_IMPORT void* windows_aligned_offset_realloc(void* block, std::size_t size,
                                                           std::size_t alignment,
                                                           std::size_t offset);
WINDOWS_PLUGIN_IMPORT void* windows_aligned_offset_recalloc(void* block, std::size_t count,
                                                            std::size_t size, std::size_t alignment,
                                                            std::size_t offset);
WINDOWS_PLUGIN_IMPORT void* windows_realloc_dbg(void* block, std::size_t size);
WINDOWS_PLUGIN_IMPORT void* windows_heap_alloc(HANDLE heap, SIZE_T size);
WINDOWS_PLUGIN_IMPORT BOOL windows_heap_free(HANDLE heap, void* block);
WINDOWS_PLUGIN_IMPORT void* windows_heap_realloc(HANDLE heap, DWORD flags, void* block,
                                                 SIZE_T size);
WINDOWS_PLUGIN_IMPORT BOOL windows_heap_destroy(HANDLE heap);
WINDOWS_PLUGIN_IMPORT void windows_replace_rtl_destroy_heap(void* replacement);
