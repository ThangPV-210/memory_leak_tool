#include <cstdlib>

// Built as two DLLs with the same code at the same address.
extern "C" __declspec(dllexport) void* twin_leak() {
    void* const block = std::malloc(40);
    // The call must not become a jump, which would leave no frame of the DLL.
    static_cast<volatile char*>(block)[0] = 1;
    return block;
}
