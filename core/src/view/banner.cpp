#include "logw/view/banner.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/text/sanitize.hpp"
#include "logw/text/width.hpp"
#include "takt/core/assert.hpp"
#include "takt/file/whole_file.hpp"

namespace logw {
namespace {

/// One line of @p text, rebuilt into @p line as parse_banner() describes: tabs become spaces up to the next tab
/// stop, each segment is sanitised, and trailing spaces are removed.
///
/// Spaces (from tabs or in the text) are only written once text follows them, and the width up to that text is
/// checked first, so that a line of tabs never grows into a string 8 times its size: a line wider than
/// kMaxBannerColumns is refused before it is built, and one of only spaces and tabs builds nothing.
/// @return kOk; kResourceLimit when the line, without its trailing spaces, is wider than kMaxBannerColumns.
[[nodiscard]] takt::Status rebuild_line(const std::string_view text, std::string& line) noexcept {
    line.clear();
    std::string segment{};
    std::size_t width{0U};    // Columns so far, the spaces not yet written included.
    std::size_t pending{0U};  // Spaces owed before the next text.
    std::size_t segment_start{0U};
    bool first_segment{true};
    // Bounded by text.size(): each round moves segment_start past a tab, or ends.
    while (segment_start <= text.size()) {
        const std::size_t tab{text.find('\t', segment_start)};
        const std::size_t segment_end{(tab == std::string_view::npos) ? text.size() : tab};
        if (!first_segment) {
            const std::size_t spaces{kBannerTabStop - (width % kBannerTabStop)};
            pending += spaces;
            width += spaces;
        }
        segment.clear();
        sanitize(text.substr(segment_start, segment_end - segment_start), segment);
        const std::size_t last{segment.find_last_not_of(' ')};
        if (last == std::string::npos) {
            pending += segment.size();  // Only spaces (or nothing): owed, not written.
            width += segment.size();
        } else {
            const std::string_view content{std::string_view{segment}.substr(0U, last + 1U)};
            const std::size_t content_width{display_width(content)};
            if ((width + content_width) > kMaxBannerColumns) {
                return takt::Status::kResourceLimit;
            }
            line.append(pending, ' ');
            line.append(content);
            const std::size_t trailing{segment.size() - content.size()};
            pending = trailing;
            width += content_width + trailing;
        }
        first_segment = false;
        if (tab == std::string_view::npos) {
            break;
        }
        segment_start = tab + 1U;
    }
    return takt::Status::kOk;
}

[[nodiscard]] Banner make_default_banner() noexcept {
    Banner banner{};
    const takt::Status status{
        parse_banner("\xE2\x96\x88     \xE2\x96\x84\xE2\x96\x80"
                     "\xE2\x96\x80\xE2\x96\x84 \xE2\x96\x84\xE2\x96\x80\xE2\x96\x80\xE2\x96\x80 "
                     "\xE2\x96\x88   \xE2\x96\x88 \xE2\x96\x88\xE2\x96\x80"
                     "\xE2\x96\x80\xE2\x96\x80 \xE2\x96\x88\xE2\x96\x80\xE2\x96\x80\xE2\x96\x84 "
                     "\xE2\x96\x88 \xE2\x96\x84\xE2\x96\x80\n"
                     "\xE2\x96\x88     \xE2\x96\x88 "
                     " \xE2\x96\x88 \xE2\x96\x88 \xE2\x96\x80\xE2\x96\x88 "
                     "\xE2\x96\x88 \xE2\x96\x84 \xE2\x96\x88 \xE2\x96\x88\xE2\x96\x80"
                     "\xE2\x96\x80  \xE2\x96\x88\xE2\x96\x80\xE2\x96\x80\xE2\x96\x84 "
                     "\xE2\x96\x88\xE2\x96\x80\xE2\x96\x84\n"
                     "\xE2\x96\x88\xE2\x96\x84\xE2\x96\x84\xE2\x96\x84\xE2\x96\x84 \xE2\x96\x80\xE2\x96\x84"
                     "\xE2\x96\x84\xE2\x96\x80 \xE2\x96\x80\xE2\x96\x84\xE2\x96\x84\xE2\x96\x80 "
                     "\xE2\x96\x88\xE2\x96\x80 \xE2\x96\x80\xE2\x96\x88 \xE2\x96\x88\xE2\x96\x84"
                     "\xE2\x96\x84\xE2\x96\x84 \xE2\x96\x88  \xE2\x96\x88 "
                     "\xE2\x96\x88  \xE2\x96\x88",
                     banner)};
    TAKT_ASSERT(takt::is_ok(status));
    // Used only by the assertion, which a release build may leave out.
    static_cast<void>(status);
    return banner;
}

}  // namespace

takt::Status parse_banner(const std::string_view text, Banner& banner) noexcept {
    if (text.size() > kMaxBannerFileBytes) {
        return takt::Status::kResourceLimit;
    }
    std::vector<std::string> lines{};
    lines.reserve(kMaxBannerRows);
    std::size_t max_columns{0U};
    std::size_t pending_empty{0U};
    bool seen_line{false};
    std::size_t position{0U};
    while (position < text.size()) {
        const std::size_t newline{text.find('\n', position)};
        const bool has_newline{newline != std::string_view::npos};
        std::size_t end{has_newline ? newline : text.size()};
        if (has_newline && (end > position) && (text[end - 1U] == '\r')) {
            --end;
        }
        std::string line{};
        const takt::Status rebuilt{rebuild_line(text.substr(position, end - position), line)};
        if (!takt::is_ok(rebuilt)) {
            return rebuilt;
        }
        if (line.empty()) {
            if (seen_line) {
                ++pending_empty;
            }
        } else {
            const std::size_t width{display_width(line)};
            if (width > kMaxBannerColumns) {
                return takt::Status::kResourceLimit;
            }
            if ((lines.size() + pending_empty + 1U) > kMaxBannerRows) {
                return takt::Status::kResourceLimit;
            }
            seen_line = true;
            lines.insert(lines.end(), pending_empty, std::string{});
            pending_empty = 0U;
            max_columns = (width > max_columns) ? width : max_columns;
            lines.push_back(std::move(line));
        }
        if (!has_newline) {
            break;
        }
        position = newline + 1U;
    }
    if (lines.empty()) {
        return takt::Status::kInvalidArgument;
    }
    Banner result{};
    result.lines = std::move(lines);
    result.columns = static_cast<std::uint32_t>(max_columns);
    banner = std::move(result);
    return takt::Status::kOk;
}

takt::Status load_banner_file(const char* const path, Banner& banner) noexcept {
    std::vector<char> buffer(kMaxBannerFileBytes + 1U);  // too large for the stack
    const takt::Result<std::size_t> count{takt::read_text_file(path, buffer)};
    if (!count.has_value()) {
        return (count.status() == takt::Status::kOutOfRange) ? takt::Status::kResourceLimit : count.status();
    }
    return parse_banner(std::string_view{buffer.data(), count.value()}, banner);
}

const Banner& default_banner() noexcept {
    // Never destroyed, so that code that runs while the program ends can still use it.
    static const Banner* const banner{new Banner{make_default_banner()}};
    return *banner;
}

namespace {

/// Columns of a picture R rows tall (fit_picture()); w, h > 0.
std::uint64_t picture_columns(const std::uint64_t w, const std::uint64_t h, const std::uint64_t rows) noexcept {
    const std::uint64_t columns{((2U * rows * w) + (h / 2U)) / h};
    return (columns < 1U) ? 1U : columns;
}

/// Rows of a picture C columns wide (fit_picture()); w, h > 0.
std::uint64_t picture_rows(const std::uint64_t w, const std::uint64_t h, const std::uint64_t columns) noexcept {
    const std::uint64_t rows{((columns * h) + w) / (2U * w)};
    return (rows < 1U) ? 1U : rows;
}

std::uint64_t smallest(const std::uint64_t a, const std::uint64_t b) noexcept {
    return (a < b) ? a : b;
}

/// Whether @p text is @p word (lower case) in any ASCII case.
bool same_ignoring_case(const std::string_view text, const std::string_view word) noexcept {
    bool same{text.size() == word.size()};
    for (std::size_t i{0U}; same && (i < text.size()); ++i) {
        const char character{text[i]};
        same = (((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character) ==
               word[i];
    }
    return same;
}

}  // namespace

Size fit_picture(const Size image, const Size screen, const std::uint32_t max_rows,
                 const std::uint32_t min_log_rows) noexcept {
    return fit_picture_with_text(image, screen, Size{}, BannerLayout::kRight, max_rows, min_log_rows);
}

bool parse_banner_layout(const std::string_view text, BannerLayout& layout) noexcept {
    bool known{true};
    if (same_ignoring_case(text, "right")) {
        layout = BannerLayout::kRight;
    } else if (same_ignoring_case(text, "below")) {
        layout = BannerLayout::kBelow;
    } else if (same_ignoring_case(text, "above")) {
        layout = BannerLayout::kAbove;
    } else {
        known = false;
    }
    return known;
}

Size fit_picture_with_text(const Size image, const Size screen, const Size text, const BannerLayout layout,
                           const std::uint32_t max_rows, const std::uint32_t min_log_rows) noexcept {
    const std::uint32_t clamped{
        (min_log_rows < 1U) ? 1U : ((min_log_rows > kMaxMinLogRows) ? kMaxMinLogRows : min_log_rows)};
    const std::int64_t header{static_cast<std::int64_t>(screen.rows) - 1 - static_cast<std::int64_t>(clamped)};
    if ((image.columns == 0U) || (image.rows == 0U) || (max_rows == 0U) || (screen.columns < kMinScreenColumns) ||
        (screen.rows < kMinScreenRows) || (header < 1)) {
        return Size{};
    }
    // What the text takes from the picture's room: columns beside it, or rows under or over it.
    const bool has_text{(text.columns > 0U) && (text.rows > 0U)};
    const bool side{layout == BannerLayout::kRight};
    const std::uint64_t text_columns{(has_text && side) ? (static_cast<std::uint64_t>(text.columns) + kBannerPartGap)
                                                        : 0U};
    const std::uint64_t text_rows{(has_text && !side) ? text.rows : 0U};
    const std::uint64_t stacked_width{(has_text && !side) ? text.columns : 0U};
    const std::uint64_t room_rows{static_cast<std::uint64_t>(header)};
    const std::uint64_t narrowest{kMinPictureColumns + text_columns};
    std::uint64_t room_columns{0U};
    std::uint64_t rows_left{0U};
    if (screen.columns >= (kBannerGap + kMinLevelColumns + ((narrowest > stacked_width) ? narrowest : stacked_width))) {
        room_columns = screen.columns - kBannerGap - kMinLevelColumns;
        rows_left = room_rows;
    } else {
        room_columns = screen.columns;
        rows_left = room_rows - smallest(kLevelCount, room_rows);
    }
    if ((room_columns <= text_columns) || (rows_left <= text_rows) || (text_columns >= kMaxBannerColumns) ||
        (text_rows >= kMaxBannerRows)) {
        return Size{};
    }
    std::uint64_t rows{smallest(smallest(max_rows, rows_left - text_rows), kMaxBannerRows - text_rows)};
    const std::uint64_t w{image.columns};
    const std::uint64_t h{image.rows};
    const std::uint64_t limit{smallest(room_columns - text_columns, kMaxBannerColumns - text_columns)};
    std::uint64_t columns{picture_columns(w, h, rows)};
    if (columns > limit) {
        columns = limit;
        rows = smallest(rows, picture_rows(w, h, columns));
    }
    // Both are at most kMaxBannerColumns and kMaxBannerRows here.
    const Size picture{static_cast<std::uint32_t>(columns), static_cast<std::uint32_t>(rows)};
    if (has_text) {
        // The picture must not hide the text: left out when the header could not show them joined.
        const Size joined{
            side ? Size{picture.columns + kBannerPartGap + text.columns,
                        (picture.rows > text.rows) ? picture.rows : text.rows}
                 : Size{(picture.columns > text.columns) ? picture.columns : text.columns, picture.rows + text.rows}};
        const Layout shown{logw::layout(LayoutInput{screen, joined, clamped})};
        if ((shown.banner.columns != joined.columns) || (shown.banner.rows != joined.rows)) {
            return Size{};
        }
    }
    return picture;
}

takt::Status join_banners(const Banner& picture, const Banner& text, const BannerLayout layout, Banner& out) noexcept {
    if (picture.empty() || text.empty()) {
        out = picture.empty() ? text : picture;
        return takt::Status::kOk;
    }
    const std::size_t picture_rows_count{picture.lines.size()};
    const std::size_t text_rows_count{text.lines.size()};
    const bool side{layout == BannerLayout::kRight};
    const std::size_t rows{side ? ((picture_rows_count > text_rows_count) ? picture_rows_count : text_rows_count)
                                : (picture_rows_count + text_rows_count)};
    const std::size_t width{side ? (static_cast<std::size_t>(picture.columns) + kBannerPartGap + text.columns)
                                 : ((picture.columns > text.columns) ? picture.columns : text.columns)};
    if ((rows > kMaxBannerRows) || (width > kMaxBannerColumns)) {
        return takt::Status::kResourceLimit;
    }
    Banner joined{};
    joined.lines.reserve(rows);
    if (side) {
        const std::size_t picture_top{(rows - picture_rows_count) / 2U};
        const std::size_t text_top{(rows - text_rows_count) / 2U};
        const std::size_t text_x{static_cast<std::size_t>(picture.columns) + kBannerPartGap};
        for (std::size_t row{0U}; row < rows; ++row) {
            std::string line{};
            if ((row >= picture_top) && ((row - picture_top) < picture_rows_count)) {
                line = picture.lines[row - picture_top];
            }
            if ((row >= text_top) && ((row - text_top) < text_rows_count)) {
                const std::string& part{text.lines[row - text_top]};
                const std::size_t used{display_width(line)};
                line.append((used < text_x) ? (text_x - used) : 0U, ' ');
                line.append(part);
            }
            joined.lines.push_back(std::move(line));
        }
    } else {
        const std::array<const Banner*, 2U> parts{
            {(layout == BannerLayout::kBelow) ? &picture : &text, (layout == BannerLayout::kBelow) ? &text : &picture}};
        for (const Banner* const part : parts) {
            const std::size_t indent{(width - part->columns) / 2U};
            for (const std::string& part_line : part->lines) {
                joined.lines.push_back(part_line.empty() ? std::string{} : (std::string(indent, ' ') + part_line));
            }
        }
    }
    std::size_t columns{0U};
    for (std::string& line : joined.lines) {
        const std::size_t last{line.find_last_not_of(' ')};
        line.resize((last == std::string::npos) ? 0U : (last + 1U));
        const std::size_t used{display_width(line)};
        columns = (used > columns) ? used : columns;
    }
    joined.columns = static_cast<std::uint32_t>(columns);
    out = std::move(joined);
    return takt::Status::kOk;
}

}  // namespace logw
