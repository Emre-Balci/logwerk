#include "logw/view/layout.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace logw {

Layout layout(const LayoutInput& input) noexcept {
    Layout result{};

    const std::uint32_t width{input.screen.columns};
    const std::uint32_t height{input.screen.rows};
    if ((width < kMinScreenColumns) || (height < kMinScreenRows)) {
        result.too_small = true;
        return result;
    }

    // The logs' guaranteed rows, clamped (rule 2).
    const std::uint32_t min_log_rows{std::clamp(input.min_log_rows, std::uint32_t{1U}, kMaxMinLogRows)};

    // Room for the header: the screen minus the separator and the logs' guaranteed rows, in signed arithmetic.
    const std::int64_t available{static_cast<std::int64_t>(height) - 1 - static_cast<std::int64_t>(min_log_rows)};
    const std::size_t level_count{std::clamp(input.level_count, std::size_t{1U}, kMaxLevels)};
    if (available < 1) {
        // No header (rule 2).
        result.first_level = level_count;
        result.logs = Rect{0U, 0U, width, height};
        return result;
    }

    const std::uint32_t header_room{static_cast<std::uint32_t>(available)};
    const std::uint32_t level_rows{(header_room < level_count) ? header_room : static_cast<std::uint32_t>(level_count)};
    result.first_level = level_count - static_cast<std::size_t>(level_rows);

    const bool has_banner{(input.banner.columns != 0U) && (input.banner.rows != 0U)};
    const std::uint32_t banner_columns{input.banner.columns};
    const std::uint32_t banner_rows{input.banner.rows};

    std::uint32_t header_rows{level_rows};
    result.levels = Rect{0U, 0U, width, level_rows};

    if (has_banner) {
        const std::uint64_t side_by_side_columns{static_cast<std::uint64_t>(banner_columns) + kBannerGap +
                                                 kMinLevelColumns};
        if ((banner_rows <= header_room) && (static_cast<std::uint64_t>(width) >= side_by_side_columns)) {
            // Rule 4a: side by side.
            result.side_by_side = true;
            result.banner = Rect{0U, 0U, banner_columns, banner_rows};
            result.levels = Rect{banner_columns + kBannerGap, 0U, width - banner_columns - kBannerGap, level_rows};
            header_rows = (banner_rows > level_rows) ? banner_rows : level_rows;
        } else if ((banner_columns <= width) && (banner_rows <= (header_room - level_rows))) {
            // Rule 4b: stacked under the banner, which is centred.
            result.side_by_side = false;
            result.banner = Rect{(width - banner_columns) / 2U, 0U, banner_columns, banner_rows};
            result.levels = Rect{0U, banner_rows, width, level_rows};
            header_rows = banner_rows + level_rows;
        } else {
            // Rule 4c: hidden.
            result.side_by_side = false;
            result.levels = Rect{0U, 0U, width, level_rows};
        }
    }

    result.separator = Rect{0U, header_rows, width, 1U};
    result.logs = Rect{0U, header_rows + 1U, width, height - header_rows - 1U};
    return result;
}

}  // namespace logw
