#include <windows.h>

#include <cstdio>

// Plugin host: loads modules without a static CRT first, then mlt.dll, which must accept them all.
int main() {
    constexpr const wchar_t* plugin_names[] = {L"resource_only.dll", L"no_crt_plugin.dll",
                                               L"indirect_crt_plugin.dll", L"app_local_crt.dll",
                                               L"mlt.dll"};
    for (const wchar_t* const name : plugin_names) {
        if (LoadLibraryW(name) == nullptr) {
            std::fprintf(stderr, "SCENARIO FAIL: cannot load %ls\n", name);
            return 1;
        }
    }
    std::fprintf(stderr, "SCENARIO OK\n");
    return 0;
}
