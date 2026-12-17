#include <mlt/mlt.h>

#include "core/version.h"
#include "runtime/report.h"

extern "C" MLT_API const char* mlt_version(void) { return mlt::core::version_string(); }

extern "C" MLT_API void mlt_report(void) { mlt::runtime::write_report(); }

// Internal: called by the lifetime object linked into the exe, not part of mlt.h.
extern "C" MLT_API void mlt_report_at_exit(void) { mlt::runtime::write_exit_report(); }
