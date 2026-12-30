#include <string_view>

#include "logw/app/about.hpp"
#include "logw/version.hpp"
#include "test_framework.hpp"

TEST_CASE(about_version_matches_the_generated_header) {
    CHECK(logw::version() == std::string_view{LOGW_VERSION_STRING});
    CHECK(logw::version().size() >= 5U);  // "0.1.0": three numbers and two dots at least
}
