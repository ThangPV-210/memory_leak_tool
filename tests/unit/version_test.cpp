#include <gtest/gtest.h>
#include <mlt/mlt.h>

#include "version.h"

TEST(Version, CoreMatchesProjectVersion) {
    EXPECT_STREQ(mlt::core::version_string(), "0.1.0");
}

TEST(Version, DllExportsSameVersion) {
    EXPECT_STREQ(mlt_version(), mlt::core::version_string());
}
