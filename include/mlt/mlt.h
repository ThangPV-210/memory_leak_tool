#pragma once

#ifdef MLT_BUILDING_DLL
#define MLT_API __declspec(dllexport)
#else
#define MLT_API __declspec(dllimport)
// Keeps the mlt.dll import even when no API is called, so the hooks always load.
#pragma comment(linker, "/include:__imp_mlt_report")
// Links the exe-side object that prints the report at exit.
#pragma comment(linker, "/include:mlt_lifetime_anchor")
#endif

#ifdef __cplusplus
extern "C" {
#endif

MLT_API const char* mlt_version(void);
// Prints the blocks still alive, grouped by allocation stack, to stderr and the debugger.
// The same report also prints automatically when the exe exits.
MLT_API void mlt_report(void);

#ifdef __cplusplus
}
#endif
