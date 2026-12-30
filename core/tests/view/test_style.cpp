#include "logw/view/style.hpp"
#include "test_framework.hpp"

// style.hpp
TEST_CASE(style_levels) {
    CHECK(logw::level_style(logw::Level::kInfo).foreground == logw::Color::kGreen);
    CHECK(logw::level_style(logw::Level::kWarn).foreground == logw::Color::kYellow);
    CHECK(logw::level_style(logw::Level::kError).bold);
    CHECK(logw::level_style(logw::Level::kFatal).background == logw::Color::kRed);
    CHECK(logw::message_style(logw::Level::kInfo) == logw::kPlainStyle);
    CHECK(logw::message_style(logw::Level::kError).foreground == logw::Color::kBrightRed);
    CHECK(logw::kDimStyle.dim);
    CHECK(logw::kDimStyle != logw::kPlainStyle);
}
