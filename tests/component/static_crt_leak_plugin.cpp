#include <cstdlib>

// Built with /MT, so mlt cannot see this block.
extern "C" __declspec(dllexport) void* static_crt_leak() { return std::malloc(56); }
