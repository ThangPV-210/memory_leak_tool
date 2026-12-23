#include <cstdlib>

// Built with /MT and without a PDB.
extern "C" __declspec(dllexport) void* static_crt_leak() { return std::malloc(56); }
