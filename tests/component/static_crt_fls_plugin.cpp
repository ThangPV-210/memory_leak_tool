#include <windows.h>

extern "C" __declspec(dllexport) void plugin_free_fls_index() { FlsFree(FlsAlloc(nullptr)); }
