#include <gtest/gtest.h>

#include "core/version.h"

TEST(Version, CoreMatchesProjectVersion) {
    EXPECT_STREQ(mlt::core::version_string(), MLT_EXPECTED_VERSION);
}
