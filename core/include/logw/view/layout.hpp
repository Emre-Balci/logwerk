/// @file layout.hpp
/// @brief Where the header (banner and level rows), the separator and the logs go on a screen of any size.
///
/// The view calls layout() at start and after every resize, and draws the frame into the rectangles it
/// returns. It is pure arithmetic: the same inputs always give the same layout.

#ifndef LOGW_VIEW_LAYOUT_HPP
#define LOGW_VIEW_LAYOUT_HPP

#include <cstddef>
#include <cstdint>

#include "logw/level/level.hpp"

namespace logw {

/// Cells of a screen or of a block of text.
struct Size final {
    std::uint32_t columns{0U};
    std::uint32_t rows{0U};
};

/// A rectangle of cells; (x, y) is its top-left cell, 0-based from the top-left of the screen. A rectangle
/// with columns == 0 or rows == 0 is empty: nothing is drawn there.
struct Rect final {
    std::uint32_t x{0U};
    std::uint32_t y{0U};
    std::uint32_t columns{0U};
    std::uint32_t rows{0U};

    [[nodiscard]] constexpr bool empty() const noexcept {
        return (columns == 0U) || (rows == 0U);
    }
};

/// The smallest screen that layout() lays out; anything smaller is `too_small`.
inline constexpr std::uint32_t kMinScreenColumns{20U};
inline constexpr std::uint32_t kMinScreenRows{2U};

/// Columns between the banner and the level rows when they sit side by side.
inline constexpr std::uint32_t kBannerGap{2U};

/// Narrowest level rows next to a banner; a narrower space puts them under the banner instead.
inline constexpr std::uint32_t kMinLevelColumns{40U};

/// Largest allowed min_log_rows.
inline constexpr std::uint32_t kMaxMinLogRows{1000U};

struct LayoutInput final {
    Size screen{};
    /// The banner's size; {0, 0} for no banner. A banner with 0 columns or 0 rows counts as no banner.
    Size banner{};
    /// Rows the logs keep at least, before the header gets any; clamped to 1 … kMaxMinLogRows.
    std::uint32_t min_log_rows{3U};
    /// The number of levels in use (LevelSet::size(), level_set.hpp), one row each; clamped to 1 … kMaxLevels.
    std::size_t level_count{kLevelCount};
};

struct Layout final {
    /// The screen is smaller than kMinScreenColumns × kMinScreenRows: every rectangle is empty and the frame
    /// shows only a short notice (frame.hpp).
    bool too_small{false};
    /// The banner sits left of the level rows (true) or above them (false). Meaningless when banner is empty.
    bool side_by_side{false};
    Rect banner{};  ///< Exactly the banner's size when shown; empty when hidden.
    Rect levels{};  ///< One row per shown level.
    /// The first shown level, as a position in the levels' order (LevelSet::at()): the level rows show the
    /// levels at first_level … level_count - 1, top to bottom, one per row, so levels.rows == level_count -
    /// first_level (or 0 with no level rows).
    std::size_t first_level{0U};
    Rect separator{};  ///< One full-width row under the header; empty when there is no header.
    Rect logs{};       ///< Full width, from under the separator (or the top) to the bottom.
};

/// Lays out a screen. With W = screen.columns, H = screen.rows, (bw, bh) the banner's size (0, 0 for none),
/// M = min_log_rows clamped to 1 … kMaxMinLogRows, and L = level_count clamped to 1 … kMaxLevels (6 by default):
///
/// 1. If W < kMinScreenColumns or H < kMinScreenRows: too_small = true, all rectangles empty, first_level = 0.
/// 2. A = H - 1 - M (computed in signed arithmetic) is the room for the header; the 1 is the separator.
///    If A < 1: no header. banner, levels and separator are empty, first_level = L, and
///    logs = {0, 0, W, H}.
/// 3. Otherwise the level rows get R = min(L, A) rows, showing the R most severe levels: first_level = L - R.
///    (So a short screen gives up TRACE first, then DEBUG, and so on; FATAL is the last level shown.)
/// 4. With no banner, case c applies. Otherwise the banner is placed, or hidden, by the first case that holds:
///    a. **Side by side** if bh <= A and W >= bw + kBannerGap + kMinLevelColumns: side_by_side = true,
///       banner = {0, 0, bw, bh}, levels = {bw + kBannerGap, 0, W - bw - kBannerGap, R}; the header has
///       max(bh, R) rows.
///    b. Else **stacked** if bw <= W and bh <= A - R: side_by_side = false, banner = {(W - bw) / 2, 0, bw, bh}
///       (centred, division rounding down), levels = {0, bh, W, R}; the header has bh + R rows.
///    c. Else **hidden**: banner empty, side_by_side = false, levels = {0, 0, W, R}; the header has R rows.
/// 5. With the header's rows called Hh: separator = {0, Hh, W, 1}, logs = {0, Hh + 1, W, H - Hh - 1}. The logs
///    always get at least M rows.
///
/// Worked examples, banner 30 × 5, M = 3:
/// | Screen   | Result |
/// |----------|--------|
/// | 120 × 40 | side by side: banner {0,0,30,5}, levels {32,0,88,6}, first 0, separator {0,6,120,1}, logs {0,7,120,33}
/// | | 60 × 40  | stacked: banner {15,0,30,5}, levels {0,5,60,6}, first 0, separator {0,11,60,1}, logs {0,12,60,28} |
/// | 60 × 12  | A = 8, R = 6, 5 > 8 - 6: hidden: levels {0,0,60,6}, separator {0,6,60,1}, logs {0,7,60,5} |
/// | 60 × 6   | A = 2, R = 2: hidden: levels {0,0,60,2}, first 4 (ERROR, FATAL), separator {0,2,60,1}, logs {0,3,60,3}
/// | | 120 × 9  | A = 5, R = 5: side by side: banner {0,0,30,5}, levels {32,0,88,5}, first 1, separator {0,5,120,1},
/// logs {0,6,120,3} | | 60 × 4   | A = 0: no header: first 6, logs {0,0,60,4} | | 19 × 40  | too small | Without a
/// banner, 80 × 24: levels {0,0,80,6}, first 0, separator {0,6,80,1}, logs {0,7,80,17}.
[[nodiscard]] Layout layout(const LayoutInput& input) noexcept;

}  // namespace logw

#endif  // LOGW_VIEW_LAYOUT_HPP
