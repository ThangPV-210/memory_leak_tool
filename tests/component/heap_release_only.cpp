#include <windows.h>

#include "scenario.h"

extern "C" __declspec(dllimport) void* plugin_alloc(HANDLE heap, SIZE_T size);
extern "C" __declspec(dllimport) void* plugin_resize(HANDLE heap, void* block, SIZE_T size);
extern "C" __declspec(dllimport) void plugin_free(HANDLE heap, void* block);

// The plugin only gets the release hooks: it drops and resizes tracked blocks, but adds none.
int main() {
    const HANDLE heap = HeapCreate(0, 0, 0);
    mlt::test::keep(plugin_alloc(heap, 40));
    mlt::test::keep(plugin_resize(heap, plugin_alloc(heap, 48), 200000));

    void* const block = HeapAlloc(heap, 0, 56);
    void* const resized = plugin_resize(heap, block, 300000);
    mlt::test::check(resized != nullptr && resized != block, "HeapReAlloc moves the block");
    plugin_free(heap, HeapAlloc(heap, 0, 64));
    mlt_report();
    return mlt::test::finish();
}
