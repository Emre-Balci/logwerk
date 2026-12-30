/// @file banner.hpp
/// @brief The header's banner: ASCII art from a text file, or the built-in one; a picture drawn as text, alone or
///        with a text (join_banners()).
///
/// A banner is a block of sanitised text lines. Colour codes in the file (e.g. art made with `letterwerk --color`)
/// are removed by sanitize(); pictures become banners through letterwerk (fit_picture()).

#ifndef LOGW_VIEW_BANNER_HPP
#define LOGW_VIEW_BANNER_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/view/layout.hpp"
#include "takt/core/status.hpp"
#include "takt/numeric/integer.hpp"

namespace logw {

/// Limits of a banner.
inline constexpr std::size_t kMaxBannerFileBytes{65536U};
inline constexpr std::uint32_t kMaxBannerRows{64U};
inline constexpr std::uint32_t kMaxBannerColumns{400U};

/// Columns of a tab stop in a banner file.
inline constexpr std::uint32_t kBannerTabStop{8U};

struct Banner final {
    std::vector<std::string> lines;  ///< Sanitised; none ends in a space.
    std::uint32_t columns{0U};       ///< The greatest display_width() of the lines.

    [[nodiscard]] Size size() const noexcept {
        return Size{columns, takt::saturating_narrow<std::uint32_t>(lines.size())};
    }

    [[nodiscard]] bool empty() const noexcept {
        return lines.empty();
    }
};

/// Makes a banner of @p text:
/// 1. @p text is split into lines at each '\n'; a '\r' directly before a '\n' is removed. A final '\n' does not
///    start another line.
/// 2. Each line is split at its tabs into segments. The line is rebuilt as: sanitize(first segment), then for
///    each following segment, spaces up to the next multiple of kBannerTabStop of the display_width() of what
///    was rebuilt so far (at least one space), then sanitize(that segment).
/// 3. Spaces at the end of each line are removed.
/// 4. Empty lines at the start and at the end are removed (empty lines between others stay).
/// 5. columns = the greatest display_width() of the lines.
/// Example: "\n  ab \r\n\tc\n\n" → lines {"  ab", "        c"}, columns 9.
/// @return kOk and @p banner replaced; kResourceLimit if text.size() > kMaxBannerFileBytes, or the result has
///         more than kMaxBannerRows lines or more than kMaxBannerColumns columns; kInvalidArgument if no line is
///         left (empty or blank text). On error @p banner is left untouched. The column limit is checked as each
///         line is rebuilt, before its tabs' spaces are written, so a line of tabs never makes a string larger
///         than the limit.
[[nodiscard]] takt::Status parse_banner(std::string_view text, Banner& banner) noexcept;

/// Reads the text file @p path (takt::read_text_file() into a buffer of kMaxBannerFileBytes + 1 bytes) and
/// makes a banner of it with parse_banner().
/// @return kOk; kResourceLimit for a file larger than kMaxBannerFileBytes (read_text_file()'s kOutOfRange);
///         the file errors of read_text_file() (kNotFound, kPermissionDenied, kInvalidArgument for a NUL in the
///         file, …); parse_banner()'s errors. On error @p banner is left untouched.
[[nodiscard]] takt::Status load_banner_file(const char* path, Banner& banner) noexcept;

/// The built-in banner: "LOGWERK" in block characters, 3 rows × 36 columns, drawn for this project. It is
/// parse_banner() of these three lines (written with \xE2… escapes in the source, so that every compiler reads
/// the same bytes):
///   "█     ▄▀▀▄ ▄▀▀▀ █   █ █▀▀▀ █▀▀▄ █ ▄▀"
///   "█     █  █ █ ▀█ █ ▄ █ █▀▀  █▀▀▄ █▀▄"
///   "█▄▄▄▄ ▀▄▄▀ ▀▄▄▀ █▀ ▀█ █▄▄▄ █  █ █  █"
/// (U+2588 █, U+2580 ▀, U+2584 ▄; every character is 1 cell). Made once, on the first call.
[[nodiscard]] const Banner& default_banner() noexcept;

/// Narrowest picture banner beside the level rows; a narrower room puts it above them (fit_picture()).
inline constexpr std::uint32_t kMinPictureColumns{4U};
/// Default and largest rows of a picture banner (`--banner-rows`).
inline constexpr std::uint32_t kDefaultPictureRows{8U};
inline constexpr std::uint32_t kMaxPictureRows{kMaxBannerRows};

/// The size, in cells, to draw a picture of @p image pixels as a banner on a screen of @p screen cells, so that
/// layout() shows it: a picture banner is drawn again at this size after every resize (logwerk's
/// `--banner-image`). A cell is taken to be twice as tall as it is wide, so a picture R rows tall is
/// cols(R) = max(1, (2·R·w + h/2) / h) columns, and one C columns wide is rows(C) = max(1, (C·h + w) / (2·w))
/// rows (w × h = image, integer division, 64-bit arithmetic).
///
/// With W × H = screen, M = min_log_rows clamped to 1 … kMaxMinLogRows, and A = H - 1 - M as in layout():
/// 1. {0, 0} (no banner) if w or h or max_rows is 0, W < kMinScreenColumns, H < kMinScreenRows, or A < 1.
/// 2. **Beside** the level rows if W >= kBannerGap + kMinLevelColumns + kMinPictureColumns: the room is
///    B = W - kBannerGap - kMinLevelColumns columns and R = min(max_rows, A, kMaxBannerRows) rows.
/// 3. Otherwise **above** them: with Rl = min(kLevelCount, A), {0, 0} if A - Rl < 1; else the room is
///    B = W columns and R = min(max_rows, A - Rl, kMaxBannerRows) rows.
/// 4. C = cols(R). If C > min(B, kMaxBannerColumns): C = min(B, kMaxBannerColumns) and R = min(R, rows(C)).
///    The result is {C, R}.
/// So layout() shows the banner: beside the level rows in case 2; in case 3 above them, or beside them when
/// the picture came out narrow enough.
///
/// Worked examples, max_rows 8, M = 3:
/// | Image      | Screen  | Result   | Why                                                    |
/// |------------|---------|----------|--------------------------------------------------------|
/// | 200 × 100  | 120 × 40 | {32, 8} | beside, B = 78, cols(8) = 32                           |
/// | 200 × 100  | 60 × 40 | {18, 5}  | beside, B = 18 < 32: rows(18) = 5                      |
/// | 200 × 100  | 40 × 30 | {32, 8}  | above: A = 26, room 20                                 |
/// | 200 × 100  | 40 × 14 | {16, 4}  | above: A = 10, Rl = 6, R = 4                           |
/// | 200 × 100  | 40 × 10 | {0, 0}   | above: A = 6 = Rl                                      |
/// | 200 × 100  | 120 × 5 | {4, 1}   | beside, A = 1                                          |
/// | 200 × 100  | 120 × 4 | {0, 0}   | A = 0                                                  |
/// | 100 × 400  | 120 × 40 | {4, 8}  | cols(8) = (1600 + 200) / 400                           |
/// | 4000 × 100 | 120 × 40 | {78, 1} | cols(8) = 640 > 78: rows(78) = 11800 / 8000 = 1        |
[[nodiscard]] Size fit_picture(Size image, Size screen, std::uint32_t max_rows, std::uint32_t min_log_rows) noexcept;

/// Where the text goes in a banner that is a picture and a text (`--banner-layout`, join_banners()).
enum class BannerLayout : std::uint8_t {
    kRight,  ///< The text right of the picture (the default).
    kBelow,  ///< The text under the picture.
    kAbove,  ///< The text over the picture.
};

/// Columns between the picture and the text with BannerLayout::kRight.
inline constexpr std::uint32_t kBannerPartGap{2U};

/// "right", "below" or "above", in any ASCII case, into @p layout.
/// @return true; false for anything else (@p layout is then left untouched).
[[nodiscard]] bool parse_banner_layout(std::string_view text, BannerLayout& layout) noexcept;

/// fit_picture() for a picture drawn together with a text of @p text cells (join_banners() with @p layout), so that
/// layout() can show them together. With an empty @p text (no columns or no rows) it is fit_picture(). Otherwise,
/// with T = text.columns + kBannerPartGap for kRight (0 for kBelow and kAbove), U = text.rows for kBelow and kAbove
/// (0 for kRight), and V = text.columns for kBelow and kAbove (0 for kRight), fit_picture()'s steps 2–4 become:
/// 2. **Beside** the level rows if W >= kBannerGap + kMinLevelColumns + max(kMinPictureColumns + T, V): B and R as
///    there, R before max_rows being the room's rows A;
/// 3. otherwise **above** them as there, the room's rows being A - Rl;
/// then {0, 0} when B <= T, the room's rows <= U, T >= kMaxBannerColumns or U >= kMaxBannerRows; else the picture's
/// room is B - T columns and R = min(max_rows, the room's rows - U, kMaxBannerRows - U) rows, and
/// 4. C = cols(R), cut as there to min(B - T, kMaxBannerColumns - T) columns;
/// 5. {0, 0} when layout() (with M) would not show a banner of the joined size — C + kBannerPartGap +
///    text.columns × max(R, text.rows) for kRight, max(C, text.columns) × (R + text.rows) otherwise — so that the
///    picture never hides a text that the header shows alone.
/// So the picture, its gap and the text fit the room fit_picture() would give the picture alone.
/// Examples, image 200 × 100, max_rows 8, M = 3:
/// | Text     | Layout | Screen   | Result  | Why                                                    |
/// |----------|--------|----------|---------|--------------------------------------------------------|
/// | 30 × 3   | kRight | 120 × 40 | {32, 8} | beside, B = 78, room 46 columns                        |
/// | 30 × 3   | kRight | 80 × 40  | {6, 2}  | beside, room 38 - 32 = 6 columns: rows(6) = 2          |
/// | 30 × 3   | kBelow | 120 × 40 | {32, 8} | beside, the room's rows 36 - 3                         |
/// | 30 × 3   | kBelow | 40 × 14  | {4, 1}  | above: A = 10, Rl = 6, 4 - 3 = 1 row                   |
/// | 30 × 3   | kAbove | 40 × 13  | {0, 0}  | above: 3 rows of room, all the text's                  |
[[nodiscard]] Size fit_picture_with_text(Size image, Size screen, Size text, BannerLayout layout,
                                         std::uint32_t max_rows, std::uint32_t min_log_rows) noexcept;

/// Joins a picture's banner @p picture and a text's banner @p text into @p out, @p layout saying where the text goes:
/// - kRight: max(picture rows, text rows) rows; the shorter part starts lower by half the difference (rounded
///   down); each row is the picture's line padded with spaces to picture.columns + kBannerPartGap cells, then the
///   text's line;
/// - kBelow: the picture's lines, then the text's; kAbove: the text's lines, then the picture's. The narrower part's
///   lines start with half the difference of the widths (rounded down) in spaces.
/// Spaces at the end of each line are removed, and columns is the greatest display_width() of the lines. When one
/// part is empty, @p out is the other.
/// Examples: picture {"abcd"}, text {"XY", "Z"} → kRight {"abcd  XY", "      Z"}; kBelow {"abcd", " XY", " Z"};
/// kAbove {" XY", " Z", "abcd"}.
/// @return kOk; kResourceLimit when the result would have more than kMaxBannerRows rows or kMaxBannerColumns
///         columns (@p out is then left untouched).
[[nodiscard]] takt::Status join_banners(const Banner& picture, const Banner& text, BannerLayout layout,
                                        Banner& out) noexcept;

}  // namespace logw

#endif  // LOGW_VIEW_BANNER_HPP
