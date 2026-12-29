#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <locale>
#include <sstream>

namespace {

void* volatile kept_block = nullptr;

// Makes the CRT of the DLL allocate for itself.
const std::locale named_locale("en-US");

}  // namespace

// Built with /MT and with /MD, at one fixed address, so that the copies can replace each other.
extern "C" __declspec(dllexport) void plugin_leak() {
    kept_block = std::malloc(40);
    kept_block = HeapAlloc(GetProcessHeap(), 0, 44);
    kept_block = nullptr;
}

// Leaves nothing behind once the DLL is unloaded.
extern "C" __declspec(dllexport) void plugin_use() {
    kept_block = std::malloc(48);
    std::free(kept_block);
    std::ostringstream text;
    text.imbue(named_locale);
    text << 1234.5;
    std::FILE* file = nullptr;
    if (fopen_s(&file, "NUL", "w") == 0) {
        std::fputs(text.str().c_str(), file);
        std::fclose(file);
    }
}
