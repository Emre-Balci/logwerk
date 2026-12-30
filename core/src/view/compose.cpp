#include "logw/view/frame.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/log/columns.hpp"
#include "logw/text/width.hpp"
#include "logw/view/log_view.hpp"
#include "takt/numeric/integer.hpp"

namespace logw {
namespace {

constexpr std::string_view kSeparatorCharacter{"\xE2\x94\x80"};  // U+2500.
constexpr std::string_view kDroppedPrefix{" dropped "};
constexpr std::string_view kDroppedSuffix{" "};
constexpr std::string_view kPlainPadding{"            "};  // kMaxLevelNameBytes spaces.
/// kMaxColumnCells + 1 spaces: pads any column to its width, then the space after it.
constexpr std::string_view kColumnPadding{"                                 "};
constexpr std::size_t kDroppedLabelCapacity{kDroppedPrefix.size() + kCountWidth + kDroppedSuffix.size()};

static_assert(kPlainPadding.size() == kMaxLevelNameBytes, "the padding fills any level name to its width");
static_assert(kColumnPadding.size() == (kMaxColumnCells + 1U), "the padding fills any column and its space");
static_assert(kLevelRowShortColumns == 14U, "the built-in names give the middle form's 14 columns");
static_assert(kLevelRowFullColumns == 35U, "the built-in names give the full form's 35 columns");

/// The columns of a level row, relative to its start, for names @p name_width cells wide.
struct RowColumns final {
    std::uint32_t count;
    std::uint32_t time;
    std::uint32_t latest;
};

[[nodiscard]] constexpr RowColumns row_columns(const std::size_t name_width) noexcept {
    const std::uint32_t count{static_cast<std::uint32_t>(name_width) + 1U};
    const std::uint32_t time{count + static_cast<std::uint32_t>(kCountWidth) + 1U};
    return RowColumns{count, time, time + static_cast<std::uint32_t>(kTimeOfDayWidth) + 1U};
}

static_assert(row_columns(kLevelNameWidth).count == 6U, "the count starts after the name and a space");
static_assert(row_columns(kLevelNameWidth).latest == 27U, "the latest text starts after the full form's time");

/// Whether every non-empty rectangle of the layout is inside the frame.
[[nodiscard]] bool layout_fits(const Layout& layout, const Size size) noexcept {
    const auto inside = [size](const Rect& rect) noexcept {
        if (rect.empty()) {
            return true;
        }
        return ((static_cast<std::uint64_t>(rect.x) + rect.columns) <= size.columns) &&
               ((static_cast<std::uint64_t>(rect.y) + rect.rows) <= size.rows);
    };
    return inside(layout.banner) && inside(layout.levels) && inside(layout.separator) && inside(layout.logs);
}

[[nodiscard]] Style summary_count_style(const std::uint64_t count) noexcept {
    if (count == 0U) {
        return kDimStyle;
    }
    Style style{};
    style.bold = true;
    return style;
}

[[nodiscard]] Style summary_time_style(const std::uint64_t count) noexcept {
    return (count == 0U) ? kDimStyle : kPlainStyle;
}

/// The count's text right-aligned in kCountWidth cells.
[[nodiscard]] std::array<char, kCountWidth> right_aligned_count(const std::uint64_t count) noexcept {
    std::array<char, kCountWidth> field{};
    field.fill(' ');
    const CountText text{format_count(count)};
    const std::size_t start{kCountWidth - text.length};
    for (std::size_t i{0U}; i < text.length; ++i) {
        field[start + i] = text.chars[i];
    }
    return field;
}

/// Frame::put() where the width that was written does not matter.
void draw(Frame& frame, const std::uint32_t x, const std::uint32_t y, const std::string_view text, const Style style,
          const std::uint32_t max_columns) noexcept {
    // The caller places what follows by the layout, not by this width.
    static_cast<void>(frame.put(x, y, text, style, max_columns));
}

/// fit() where the width that was used does not matter.
void append_fitting(const std::string_view text, const std::size_t width, std::string& out) noexcept {
    // At most width cells, and nothing is padded to them.
    static_cast<void>(fit(text, width, out));
}

void draw_banner(const Banner& banner, const Layout& layout, Frame& frame) noexcept {
    const Rect& rect{layout.banner};
    if (rect.empty()) {
        return;
    }
    const std::size_t rows{(static_cast<std::size_t>(rect.rows) < banner.lines.size())
                               ? static_cast<std::size_t>(rect.rows)
                               : banner.lines.size()};
    for (std::size_t i{0U}; i < rows; ++i) {
        const std::uint32_t y{rect.y + static_cast<std::uint32_t>(i)};
        draw(frame, rect.x, y, banner.lines[i], kPlainStyle, rect.columns);
    }
}

void draw_latest_text(const std::string_view text, const Style style, const std::uint32_t x, const std::uint32_t y,
                      const std::uint32_t columns, Frame& frame, std::string& scratch) noexcept {
    scratch.clear();
    append_fitting(text, columns, scratch);
    draw(frame, x, y, scratch, style, columns);
}

/// A search's marks on one log line: the text, its case, and the style of its marks there.
struct Marks final {
    std::string_view text;
    bool match_case;
    Style style;
};

/// Frame::put() of @p text, with the places where marks.text occurs in @p mark style.
/// @return the number of cells written.
std::uint32_t put_marked(Frame& frame, const std::uint32_t x, const std::uint32_t y, const std::string_view text,
                         const Style style, const std::uint32_t max_columns, const Marks& marks) noexcept {
    if (marks.text.empty()) {
        return frame.put(x, y, text, style, max_columns);
    }
    std::uint32_t written{0U};
    std::size_t at{0U};
    // Bounded by the text: each round moves at forwards, by a mark's length at least.
    while ((at < text.size()) && (written < max_columns)) {
        const std::size_t found{find_text(text, marks.text, marks.match_case, at)};
        const std::size_t plain_end{(found == std::string_view::npos) ? text.size() : found};
        if (plain_end > at) {
            written += frame.put(x + written, y, text.substr(at, plain_end - at), style, max_columns - written);
        }
        if (found == std::string_view::npos) {
            at = text.size();
        } else {
            if (written < max_columns) {
                written += frame.put(x + written, y, text.substr(found, marks.text.size()), marks.style,
                                     max_columns - written);
            }
            at = found + marks.text.size();
        }
    }
    return written;
}

void draw_level_rows(const LogStore& store, const Layout& layout, const ComposeOptions& options, Frame& frame,
                     std::string& scratch) noexcept {
    const Rect& rect{layout.levels};
    const LevelSet& levels{store.levels()};
    const std::size_t name_width{levels.name_width()};
    const RowColumns columns{row_columns(name_width)};
    const std::uint32_t full{level_row_full_columns(name_width)};
    const std::uint32_t short_form{level_row_short_columns(name_width)};
    for (std::uint32_t i{0U}; i < rect.rows; ++i) {
        const Level level{levels.at(layout.first_level + static_cast<std::size_t>(i))};
        const LevelSummary& summary{store.summary(level)};
        const std::uint32_t y{rect.y + i};
        const std::uint32_t width{rect.columns};
        const Style message{levels.message_style(level)};

        const Style name_style{(summary.count == 0U) ? kDimStyle : levels.info(level).style};
        draw(frame, rect.x, y, levels.name(level), name_style, width);

        const std::array<char, kCountWidth> count_field{right_aligned_count(summary.count)};
        const std::string_view count_text{count_field.data(), count_field.size()};
        const Style count_style{summary_count_style(summary.count)};

        if (width >= full) {
            draw(frame, rect.x + columns.count, y, count_text, count_style, static_cast<std::uint32_t>(kCountWidth));

            if (summary.has_latest) {
                const TimeOfDayText time{format_time_of_day(summary.latest_unix_ms, options.utc_offset_minutes)};
                draw(frame, rect.x + columns.time, y, std::string_view{time.data(), time.size()},
                     summary_time_style(summary.count), static_cast<std::uint32_t>(kTimeOfDayWidth));
            } else {
                draw(frame, rect.x + columns.time, y, kNoTime, summary_time_style(summary.count),
                     static_cast<std::uint32_t>(kTimeOfDayWidth));
            }

            draw_latest_text(summary.latest_text, message, rect.x + columns.latest, y, width - columns.latest, frame,
                             scratch);
        } else if (width >= short_form) {
            draw(frame, rect.x + columns.count, y, count_text, count_style, static_cast<std::uint32_t>(kCountWidth));
            draw_latest_text(summary.latest_text, message, rect.x + short_form, y, width - short_form, frame, scratch);
        } else {
            const std::uint32_t count_columns{(width > columns.count) ? (width - columns.count) : 0U};
            draw(frame, rect.x + columns.count, y, count_text, count_style, count_columns);
        }
    }
}

/// The note of the separator (ComposeOptions::note) from its third cell up to @p end (exclusive).
void draw_note(const ComposeOptions& options, const Rect& rect, const std::uint32_t end, Frame& frame,
               std::string& scratch) noexcept {
    const std::uint32_t start{rect.x + 2U};
    const std::uint32_t room{(end > start) ? (end - start) : 0U};
    const std::uint32_t text_cells{(room > 2U) ? (room - 2U) : 0U};
    if (options.note.empty() || (text_cells < kMinNoteCells)) {
        return;
    }
    scratch.clear();
    scratch.push_back(' ');
    append_fitting(options.note, text_cells, scratch);
    scratch.push_back(' ');
    const Style style{options.note_error ? level_style(Level::kError) : kDimStyle};
    draw(frame, start, rect.y, scratch, style, room);
}

void draw_separator(const LogStore& store, const Layout& layout, const ComposeOptions& options, Frame& frame,
                    std::string& scratch) noexcept {
    const Rect& rect{layout.separator};
    if (rect.empty()) {
        return;
    }
    for (std::uint32_t i{0U}; i < rect.columns; ++i) {
        draw(frame, rect.x + i, rect.y, kSeparatorCharacter, kDimStyle, 1U);
    }

    // The note ends before the last 2 cells, or a cell before the dropped label.
    std::uint32_t note_end{rect.x + ((rect.columns > 2U) ? (rect.columns - 2U) : 0U)};
    const std::uint64_t dropped{store.dropped()};
    if (dropped > 0U) {
        const CountText count{format_count(dropped)};
        const std::uint32_t label_columns{
            takt::saturating_narrow<std::uint32_t>(kDroppedPrefix.size() + count.length + kDroppedSuffix.size())};
        if ((static_cast<std::uint64_t>(label_columns) + 4U) <= rect.columns) {
            std::array<char, kDroppedLabelCapacity> label{};
            std::size_t position{0U};
            for (const char character : kDroppedPrefix) {
                label[position] = character;
                ++position;
            }
            for (std::size_t i{0U}; i < count.length; ++i) {
                label[position] = count.chars[i];
                ++position;
            }
            label[position] = kDroppedSuffix[0U];

            const std::uint32_t x{rect.x + rect.columns - label_columns - 2U};
            draw(frame, x, rect.y, std::string_view{label.data(), label_columns}, level_style(Level::kWarn),
                 label_columns);
            note_end = x - 1U;  // x >= rect.x + 2: the label leaves 4 cells.
        }
    }
    draw_note(options, rect, note_end, frame, scratch);
}

/// The status row (ComposeOptions::status) on row @p y of @p rect, padded with spaces to its width.
void draw_status(const ComposeOptions& options, const Rect& rect, const std::uint32_t y, Frame& frame,
                 std::string& scratch) noexcept {
    scratch.clear();
    const std::size_t used{fit(options.status, rect.columns, scratch)};
    const std::size_t pad{(used < rect.columns) ? (rect.columns - used) : 0U};
    scratch.append(pad, ' ');
    draw(frame, rect.x, y, scratch, kStatusStyle, rect.columns);
}

/// One log line on row @p y, from x = 0, in @p columns cells (compose_frame()'s "Logs").
void draw_log_line(const LogStore& store, const StoredLine& line, const std::uint32_t y, const std::uint32_t columns,
                   const ComposeOptions& options, const Marks& marks, Frame& frame, std::string& scratch) noexcept {
    std::uint32_t x{0U};
    std::uint32_t left{columns};

    if (options.show_time) {
        const TimeOfDayText time{format_time_of_day(line.unix_ms, options.utc_offset_minutes)};
        const std::uint32_t written{frame.put(x, y, std::string_view{time.data(), time.size()}, kDimStyle, left)};
        x += written;
        left -= written;
        if (left > 0U) {
            const std::uint32_t space{frame.put(x, y, " ", kPlainStyle, 1U)};
            x += space;
            left -= space;
        }
    }

    const LevelSet& levels{store.levels()};
    const std::size_t name_width{levels.name_width()};
    const std::string_view name{levels.name(line.level)};
    const std::uint32_t name_written{frame.put(x, y, name, levels.info(line.level).style, left)};
    x += name_written;
    left -= name_written;

    const std::size_t padding{(name.size() < name_width) ? (name_width - name.size()) : 0U};
    if ((left > 0U) && (padding > 0U)) {
        const std::uint32_t written{frame.put(x, y, kPlainPadding.substr(0U, padding), kPlainStyle, left)};
        x += written;
        left -= written;
    }
    if (left > 0U) {
        const std::uint32_t space{frame.put(x, y, " ", kPlainStyle, 1U)};
        x += space;
        left -= space;
    }
    // The columns (log/columns.hpp), each as wide as its widest value so far, then one space.
    const std::size_t column_count{store.column_names().size()};
    for (std::size_t c{0U}; (c < column_count) && (left > 0U); ++c) {
        const std::size_t width{store.column_width(c)};
        if (width > 0U) {
            scratch.clear();
            const std::size_t used{fit(line.columns.at(c), width, scratch)};
            const std::uint32_t written{put_marked(frame, x, y, scratch, kPlainStyle, left, marks)};
            x += written;
            left -= written;
            const std::size_t pad{((used < width) ? (width - used) : 0U) + 1U};
            const std::uint32_t padded{frame.put(x, y, kColumnPadding.substr(0U, pad), kPlainStyle, left)};
            x += padded;
            left -= padded;
        }
    }
    if (left > 0U) {
        scratch.clear();
        append_fitting(line.text, left, scratch);
        // The text is the last part of the line: nothing is placed after it.
        static_cast<void>(put_marked(frame, x, y, scratch, levels.message_style(line.level), left, marks));
    }
}

void draw_logs(const LogStore& store, const Layout& layout, const ComposeOptions& options, Frame& frame,
               std::string& scratch) noexcept {
    const Rect& rect{layout.logs};
    if (rect.empty()) {
        return;
    }
    std::uint32_t rows{rect.rows};
    if (!options.status.empty()) {
        --rows;
        draw_status(options, rect, rect.y + rows, frame, scratch);
    }

    const std::size_t total{(options.lines != nullptr) ? options.lines->size() : store.size()};
    const std::size_t end{(options.lines_end < total) ? options.lines_end : total};
    const std::uint32_t shown{(end < rows) ? static_cast<std::uint32_t>(end) : rows};
    const std::size_t first_line{end - static_cast<std::size_t>(shown)};
    const std::uint32_t first_row{rect.y + rows - shown};
    const std::uint64_t first_number{store.total() - store.size()};

    for (std::uint32_t i{0U}; i < shown; ++i) {
        const std::size_t position{first_line + i};
        const std::size_t index{(options.lines != nullptr) ? options.lines->store_index(position, store) : position};
        const std::uint64_t number{(options.lines != nullptr) ? options.lines->number(position)
                                                              : (first_number + position)};
        const bool current{options.has_current && (number == options.current)};
        const Marks marks{options.mark, options.mark_case, current ? kCurrentMarkStyle : kMarkStyle};
        draw_log_line(store, store.line(index), first_row + i, rect.columns, options, marks, frame, scratch);
    }
}

}  // namespace

takt::Status compose_frame(const LogStore& store, const Banner& banner, const Layout& layout,
                           const ComposeOptions& options, Frame& frame) noexcept {
    const Size size{frame.size()};
    if (!layout_fits(layout, size)) {
        return takt::Status::kInvalidArgument;
    }
    frame.clear();

    std::string scratch{};
    if (layout.too_small) {
        scratch.clear();
        append_fitting(kTooSmallText, size.columns, scratch);
        draw(frame, 0U, 0U, scratch, kPlainStyle, size.columns);
        return takt::Status::kOk;
    }

    draw_banner(banner, layout, frame);
    draw_level_rows(store, layout, options, frame, scratch);
    draw_separator(store, layout, options, frame, scratch);
    draw_logs(store, layout, options, frame, scratch);
    return takt::Status::kOk;
}

}  // namespace logw
