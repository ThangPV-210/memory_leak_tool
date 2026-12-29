#include <cstdlib>
#include <cstring>

#include "scenario.h"
#include "windows_plugin.h"

// Usage: free, resize or resize_only. A block of the exe that ends in a Windows DLL is no leak.
int main(int argument_count, char** arguments) {
    const char* const mode = argument_count > 1 ? arguments[1] : "";
    void* const block = std::malloc(100);
    if (std::strcmp(mode, "free") == 0) {
        windows_free(block);
    } else {
        void* const resized = windows_realloc(block, 300'000);
        mlt::test::check(resized != nullptr, "realloc");
        if (std::strcmp(mode, "resize") == 0) {
            windows_free(resized);
        } else {
            mlt::test::check(std::strcmp(mode, "resize_only") == 0, "known mode");
            std::free(resized);
        }
    }
    return mlt::test::finish();
}
