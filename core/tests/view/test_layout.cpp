#include <array>
#include <cstdint>

#include "logw/view/layout.hpp"
#include "test_framework.hpp"

namespace {

[[nodiscard]] bool same_rect(const logw::Rect& actual, const logw::Rect& expected) noexcept {
    return (actual.x == expected.x) && (actual.y == expected.y) && (actual.columns == expected.columns) &&
           (actual.rows == expected.rows);
}

[[nodiscard]] bool overlaps(const logw::Rect& first, const logw::Rect& second) noexcept {
    if (first.empty() || second.empty()) {
        return false;
    }
    const std::uint64_t first_right = static_cast<std::uint64_t>(first.x) + first.columns;
    const std::uint64_t second_right = static_cast<std::uint64_t>(second.x) + second.columns;
    const std::uint64_t first_bottom = static_cast<std::uint64_t>(first.y) + first.rows;
    const std::uint64_t second_bottom = static_cast<std::uint64_t>(second.y) + second.rows;
    return (first.x < second_right) && (second.x < first_right) && (first.y < second_bottom) &&
           (second.y < first_bottom);
}

[[nodiscard]] bool inside_screen(const logw::Rect& rect, const logw::Size screen) noexcept {
    if (rect.empty()) {
        return true;
    }
    const std::uint64_t right = static_cast<std::uint64_t>(rect.x) + rect.columns;
    const std::uint64_t bottom = static_cast<std::uint64_t>(rect.y) + rect.rows;
    return (right <= screen.columns) && (bottom <= screen.rows);
}

}  // namespace

TEST_CASE(layout_rect_empty) {
    CHECK(logw::Rect{}.empty());
    CHECK(!(logw::Rect{0U, 0U, 1U, 1U}.empty()));
}

// Every row of layout.hpp's table of worked examples, banner 30 x 5 and M = 3.
TEST_CASE(layout_worked_examples_with_banner) {
    const logw::LayoutInput input{logw::Size{120U, 40U}, logw::Size{30U, 5U}, 3U};
    const logw::Layout result = logw::layout(input);
    CHECK(!result.too_small);
    CHECK(result.side_by_side);
    CHECK(same_rect(result.banner, logw::Rect{0U, 0U, 30U, 5U}));
    CHECK(same_rect(result.levels, logw::Rect{32U, 0U, 88U, 6U}));
    CHECK(result.first_level == 0U);
    CHECK(same_rect(result.separator, logw::Rect{0U, 6U, 120U, 1U}));
    CHECK(same_rect(result.logs, logw::Rect{0U, 7U, 120U, 33U}));

    const logw::Layout stacked = logw::layout(logw::LayoutInput{logw::Size{60U, 40U}, logw::Size{30U, 5U}, 3U});
    CHECK(!stacked.too_small);
    CHECK(!stacked.side_by_side);
    CHECK(same_rect(stacked.banner, logw::Rect{15U, 0U, 30U, 5U}));
    CHECK(same_rect(stacked.levels, logw::Rect{0U, 5U, 60U, 6U}));
    CHECK(stacked.first_level == 0U);
    CHECK(same_rect(stacked.separator, logw::Rect{0U, 11U, 60U, 1U}));
    CHECK(same_rect(stacked.logs, logw::Rect{0U, 12U, 60U, 28U}));

    const logw::Layout hidden = logw::layout(logw::LayoutInput{logw::Size{60U, 12U}, logw::Size{30U, 5U}, 3U});
    CHECK(!hidden.too_small);
    CHECK(!hidden.side_by_side);
    CHECK(hidden.banner.empty());
    CHECK(same_rect(hidden.levels, logw::Rect{0U, 0U, 60U, 6U}));
    CHECK(hidden.first_level == 0U);
    CHECK(same_rect(hidden.separator, logw::Rect{0U, 6U, 60U, 1U}));
    CHECK(same_rect(hidden.logs, logw::Rect{0U, 7U, 60U, 5U}));

    const logw::Layout short_levels = logw::layout(logw::LayoutInput{logw::Size{60U, 6U}, logw::Size{30U, 5U}, 3U});
    CHECK(!short_levels.too_small);
    CHECK(!short_levels.side_by_side);
    CHECK(short_levels.banner.empty());
    CHECK(same_rect(short_levels.levels, logw::Rect{0U, 0U, 60U, 2U}));
    CHECK(short_levels.first_level == 4U);
    CHECK(same_rect(short_levels.separator, logw::Rect{0U, 2U, 60U, 1U}));
    CHECK(same_rect(short_levels.logs, logw::Rect{0U, 3U, 60U, 3U}));

    const logw::Layout few_rows = logw::layout(logw::LayoutInput{logw::Size{120U, 9U}, logw::Size{30U, 5U}, 3U});
    CHECK(!few_rows.too_small);
    CHECK(few_rows.side_by_side);
    CHECK(same_rect(few_rows.banner, logw::Rect{0U, 0U, 30U, 5U}));
    CHECK(same_rect(few_rows.levels, logw::Rect{32U, 0U, 88U, 5U}));
    CHECK(few_rows.first_level == 1U);
    CHECK(same_rect(few_rows.separator, logw::Rect{0U, 5U, 120U, 1U}));
    CHECK(same_rect(few_rows.logs, logw::Rect{0U, 6U, 120U, 3U}));

    const logw::Layout no_header = logw::layout(logw::LayoutInput{logw::Size{60U, 4U}, logw::Size{30U, 5U}, 3U});
    CHECK(!no_header.too_small);
    CHECK(!no_header.side_by_side);
    CHECK(no_header.banner.empty());
    CHECK(no_header.levels.empty());
    CHECK(no_header.first_level == logw::kLevelCount);
    CHECK(no_header.separator.empty());
    CHECK(same_rect(no_header.logs, logw::Rect{0U, 0U, 60U, 4U}));

    const logw::Layout too_small = logw::layout(logw::LayoutInput{logw::Size{19U, 40U}, logw::Size{30U, 5U}, 3U});
    CHECK(too_small.too_small);
    CHECK(!too_small.side_by_side);
    CHECK(too_small.banner.empty());
    CHECK(too_small.levels.empty());
    CHECK(too_small.first_level == 0U);
    CHECK(too_small.separator.empty());
    CHECK(too_small.logs.empty());
}

TEST_CASE(layout_worked_example_without_banner) {
    const logw::Layout result = logw::layout(logw::LayoutInput{logw::Size{80U, 24U}, logw::Size{}, 3U});
    CHECK(!result.too_small);
    CHECK(!result.side_by_side);
    CHECK(result.banner.empty());
    CHECK(same_rect(result.levels, logw::Rect{0U, 0U, 80U, 6U}));
    CHECK(result.first_level == 0U);
    CHECK(same_rect(result.separator, logw::Rect{0U, 6U, 80U, 1U}));
    CHECK(same_rect(result.logs, logw::Rect{0U, 7U, 80U, 17U}));
}

TEST_CASE(layout_min_log_rows_clamped_low) {
    const logw::Layout result = logw::layout(logw::LayoutInput{logw::Size{80U, 8U}, logw::Size{}, 0U});
    CHECK(!result.too_small);
    CHECK(!result.side_by_side);
    CHECK(result.banner.empty());
    CHECK(same_rect(result.levels, logw::Rect{0U, 0U, 80U, 6U}));
    CHECK(result.first_level == 0U);
    CHECK(same_rect(result.separator, logw::Rect{0U, 6U, 80U, 1U}));
    CHECK(same_rect(result.logs, logw::Rect{0U, 7U, 80U, 1U}));
}

TEST_CASE(layout_min_log_rows_clamped_high) {
    const logw::Layout result = logw::layout(logw::LayoutInput{logw::Size{80U, 24U}, logw::Size{}, 5000U});
    CHECK(!result.too_small);
    CHECK(!result.side_by_side);
    CHECK(result.banner.empty());
    CHECK(result.levels.empty());
    CHECK(result.first_level == logw::kLevelCount);
    CHECK(result.separator.empty());
    CHECK(same_rect(result.logs, logw::Rect{0U, 0U, 80U, 24U}));
}

TEST_CASE(layout_zero_sized_banner_is_no_banner) {
    const logw::Layout none = logw::layout(logw::LayoutInput{logw::Size{80U, 24U}, logw::Size{}, 3U});
    const logw::Layout no_columns = logw::layout(logw::LayoutInput{logw::Size{80U, 24U}, logw::Size{0U, 5U}, 3U});
    const logw::Layout no_rows = logw::layout(logw::LayoutInput{logw::Size{80U, 24U}, logw::Size{30U, 0U}, 3U});
    CHECK(same_rect(no_columns.banner, none.banner));
    CHECK(same_rect(no_columns.levels, none.levels));
    CHECK(same_rect(no_columns.separator, none.separator));
    CHECK(same_rect(no_columns.logs, none.logs));
    CHECK(same_rect(no_rows.banner, none.banner));
    CHECK(same_rect(no_rows.levels, none.levels));
    CHECK(same_rect(no_rows.separator, none.separator));
    CHECK(same_rect(no_rows.logs, none.logs));
    CHECK(no_columns.first_level == none.first_level);
    CHECK(no_rows.first_level == none.first_level);
    CHECK(no_columns.too_small == none.too_small);
    CHECK(no_rows.too_small == none.too_small);
    CHECK(no_columns.side_by_side == none.side_by_side);
    CHECK(no_rows.side_by_side == none.side_by_side);
}

TEST_CASE(layout_small_screens) {
    const logw::Layout two_rows = logw::layout(logw::LayoutInput{logw::Size{20U, 2U}, logw::Size{}, 3U});
    CHECK(!two_rows.too_small);
    CHECK(two_rows.levels.empty());
    CHECK(two_rows.first_level == logw::kLevelCount);
    CHECK(two_rows.separator.empty());
    CHECK(same_rect(two_rows.logs, logw::Rect{0U, 0U, 20U, 2U}));

    const logw::Layout one_row = logw::layout(logw::LayoutInput{logw::Size{20U, 1U}, logw::Size{}, 3U});
    CHECK(one_row.too_small);
    CHECK(one_row.logs.empty());

    const logw::Layout narrow = logw::layout(logw::LayoutInput{logw::Size{19U, 40U}, logw::Size{}, 3U});
    CHECK(narrow.too_small);
    CHECK(narrow.logs.empty());
}

TEST_CASE(layout_side_by_side_boundary) {
    const logw::Layout side_by_side = logw::layout(logw::LayoutInput{logw::Size{72U, 40U}, logw::Size{30U, 5U}, 3U});
    CHECK(!side_by_side.too_small);
    CHECK(side_by_side.side_by_side);
    CHECK(same_rect(side_by_side.banner, logw::Rect{0U, 0U, 30U, 5U}));
    CHECK(same_rect(side_by_side.levels, logw::Rect{32U, 0U, 40U, 6U}));
    CHECK(side_by_side.first_level == 0U);
    CHECK(same_rect(side_by_side.separator, logw::Rect{0U, 6U, 72U, 1U}));
    CHECK(same_rect(side_by_side.logs, logw::Rect{0U, 7U, 72U, 33U}));

    const logw::Layout stacked = logw::layout(logw::LayoutInput{logw::Size{71U, 40U}, logw::Size{30U, 5U}, 3U});
    CHECK(!stacked.too_small);
    CHECK(!stacked.side_by_side);
    CHECK(same_rect(stacked.banner, logw::Rect{20U, 0U, 30U, 5U}));
    CHECK(same_rect(stacked.levels, logw::Rect{0U, 5U, 71U, 6U}));
    CHECK(stacked.first_level == 0U);
    CHECK(same_rect(stacked.separator, logw::Rect{0U, 11U, 71U, 1U}));
    CHECK(same_rect(stacked.logs, logw::Rect{0U, 12U, 71U, 28U}));
}

TEST_CASE(layout_banner_wider_than_screen_is_hidden) {
    const logw::Layout result = logw::layout(logw::LayoutInput{logw::Size{60U, 40U}, logw::Size{100U, 5U}, 3U});
    CHECK(!result.too_small);
    CHECK(!result.side_by_side);
    CHECK(result.banner.empty());
    CHECK(same_rect(result.levels, logw::Rect{0U, 0U, 60U, 6U}));
    CHECK(result.first_level == 0U);
    CHECK(same_rect(result.separator, logw::Rect{0U, 6U, 60U, 1U}));
    CHECK(same_rect(result.logs, logw::Rect{0U, 7U, 60U, 33U}));
}

TEST_CASE(layout_banner_too_tall_to_stack_is_hidden) {
    const logw::Layout result = logw::layout(logw::LayoutInput{logw::Size{120U, 12U}, logw::Size{30U, 10U}, 3U});
    CHECK(!result.too_small);
    CHECK(!result.side_by_side);
    CHECK(result.banner.empty());
    CHECK(same_rect(result.levels, logw::Rect{0U, 0U, 120U, 6U}));
    CHECK(result.first_level == 0U);
    CHECK(same_rect(result.separator, logw::Rect{0U, 6U, 120U, 1U}));
    CHECK(same_rect(result.logs, logw::Rect{0U, 7U, 120U, 5U}));
}

// The invariants of the header's rules over every small screen, several banners and min_log_rows values.
TEST_CASE(layout_sweep_invariants) {
    constexpr std::array<logw::Size, 5U> kBanners{{
        logw::Size{0U, 0U},
        logw::Size{30U, 5U},
        logw::Size{10U, 2U},
        logw::Size{50U, 10U},
        logw::Size{200U, 3U},
    }};
    constexpr std::array<std::uint32_t, 3U> kMinLogRows{1U, 3U, 7U};

    for (std::uint32_t width = 0U; width <= 130U; ++width) {
        for (std::uint32_t height = 0U; height <= 60U; ++height) {
            for (const logw::Size banner : kBanners) {
                for (const std::uint32_t min_log_rows : kMinLogRows) {
                    const logw::Size screen{width, height};
                    const logw::Layout result = logw::layout(logw::LayoutInput{screen, banner, min_log_rows});

                    CHECK(result.too_small == ((width < logw::kMinScreenColumns) || (height < logw::kMinScreenRows)));
                    if (result.too_small) {
                        CHECK(result.banner.empty());
                        CHECK(result.levels.empty());
                        CHECK(result.separator.empty());
                        CHECK(result.logs.empty());
                        continue;
                    }

                    CHECK(result.logs.x == 0U);
                    CHECK(result.logs.columns == width);
                    CHECK(result.logs.y + result.logs.rows == height);
                    const std::uint32_t wanted_rows = (min_log_rows < height) ? min_log_rows : height;
                    CHECK(result.logs.rows >= wanted_rows);

                    CHECK(inside_screen(result.banner, screen));
                    CHECK(inside_screen(result.levels, screen));
                    CHECK(inside_screen(result.separator, screen));
                    CHECK(inside_screen(result.logs, screen));
                    CHECK(!overlaps(result.banner, result.levels));

                    if (!result.levels.empty()) {
                        CHECK(result.levels.rows == logw::kLevelCount - result.first_level);
                        CHECK(result.separator.y + 1U == result.logs.y);
                        CHECK(result.separator.columns == width);
                    } else {
                        CHECK(result.first_level == logw::kLevelCount);
                        CHECK(result.separator.empty());
                        CHECK(result.logs.y == 0U);
                    }

                    if ((banner.columns == 0U) || (banner.rows == 0U)) {
                        CHECK(result.banner.empty());
                    } else if (!result.banner.empty()) {
                        CHECK(result.banner.columns == banner.columns);
                        CHECK(result.banner.rows == banner.rows);
                    }
                }
            }
        }
    }
}
