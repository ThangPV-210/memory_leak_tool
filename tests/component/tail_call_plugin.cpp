#include <cstdlib>
#include <new>

// Optimized, these jump to malloc and free, which then see the plugin's caller as their own.
void* operator new(std::size_t size) { return std::malloc(size); }

void operator delete(void* ptr) noexcept { std::free(ptr); }

void operator delete(void* ptr, std::size_t) noexcept { std::free(ptr); }

extern "C" __declspec(dllexport) int* plugin_new_number() { return new int; }

extern "C" __declspec(dllexport) void plugin_delete_number(int* number) { delete number; }
