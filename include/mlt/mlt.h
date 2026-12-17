#pragma once

#ifdef MLT_BUILDING_DLL
#define MLT_API __declspec(dllexport)
#else
#define MLT_API __declspec(dllimport)
// Keeps the mlt.dll import even when no API is called, so the hooks always load.
#pragma comment(linker, "/include:__imp_mlt_report")
#endif

#ifdef __cplusplus
extern "C" {
#endif

MLT_API const char* mlt_version(void);
// Prints the blocks still alive, grouped by allocation stack, to stderr.
MLT_API void mlt_report(void);

#ifdef __cplusplus
}
#endif
