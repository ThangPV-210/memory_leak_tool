#pragma once

#ifdef MLT_BUILDING_DLL
#define MLT_API __declspec(dllexport)
#else
#define MLT_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

MLT_API const char* mlt_version(void);

#ifdef __cplusplus
}
#endif
