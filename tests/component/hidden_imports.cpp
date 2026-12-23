#include <windows.h>

#include <cstdio>

// Plugin host: a packed module has no usable import table, so mlt cannot know that it is /MT.
int main() {
    const HMODULE plugin = LoadLibraryW(L"static_crt_leak_plugin.dll");
    auto* const base = reinterpret_cast<unsigned char*>(plugin);
    auto* const headers = reinterpret_cast<IMAGE_NT_HEADERS*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    IMAGE_DATA_DIRECTORY& imports =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    DWORD protection = 0;
    if (!VirtualProtect(&imports, sizeof(imports), PAGE_READWRITE, &protection)) {
        std::fprintf(stderr, "SCENARIO FAIL: cannot change the header\n");
        return 1;
    }
    imports = {};
    if (LoadLibraryW(L"mlt.dll") == nullptr) {
        std::fprintf(stderr, "SCENARIO FAIL: cannot load mlt.dll\n");
        return 1;
    }
    reinterpret_cast<void* (*)()>(GetProcAddress(plugin, "static_crt_leak"))();
    std::fprintf(stderr, "SCENARIO OK\n");
    return 0;
}
