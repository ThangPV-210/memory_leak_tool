#include <mlt/mlt.h>

#include "core/version.h"
#include "runtime/report.h"

extern "C" MLT_API const char* mlt_version(void) { return mlt::core::version_string(); }

extern "C" MLT_API void mlt_report(void) { mlt::runtime::write_raw_report(); }
