#include <mlt/mlt.h>

#include "core/version.h"

extern "C" MLT_API const char* mlt_version(void) { return mlt::core::version_string(); }
