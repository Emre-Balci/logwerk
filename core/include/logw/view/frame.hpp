/// @file frame.hpp
/// @brief A screen's worth of cells: drawn from the store, the banner and the layout, then encoded as one string
///        of terminal escape sequences.
///
/// The view composes a whole frame and writes it at once. Frames are plain data, so
/// the tests compare them as text (Frame::row_text()) without a terminal.

#ifndef LOGW_VIEW_FRAME_HPP
#define LOGW_VIEW_FRAME_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/store.hpp"
#include "logw/text/format.hpp"
#include "logw/view/banner.hpp"
#include "logw/view/layout.hpp"
#include "logw/view/log_view.hpp"
#include "logw/view/style.hpp"
#include "takt/core/status.hpp"
#include "takt/numeric/integer.hpp"

namespace logw {

/// Largest frame.
inline constexpr std::uint32_t kMaxFrameColumns{1000U};
inline constexpr std::uint32_t kMaxFrameRows{1000U};

/// Bytes a cell holds: one code point (at most 4 bytes) and the 0-width code points after it, while they fit.
inline constexpr std::size_t kCellBytes{8U};

/// One cell. A blank cell is one space in kPlainStyle. A 2-cell character is stored in its left cell
/// (width 2), and the cell to its right is a continuation (width 0, length 0), which is never drawn by itself.
struct Cell final {
    std::array<char, kCellBytes> bytes{' '};
    std::uint8_t length{1U};
    std::uint8_t width{1U};
    Style style{};
};

class Frame final {
public:
    Frame() noexcept = default;

    /// Makes the frame @p size, every cell blank.
    /// @return kOk; kInvalidArgument if columns or rows is above kMaxFrameColumns / kMaxFrameRows (the frame is
    ///         then left as it was). A size with 0 columns or rows is allowed (an empty frame).
    [[nodiscard]] takt::Status resize(Size size) noexcept;

    [[nodiscard]] Size size() const noexcept;

    /// Makes every cell blank.
    void clear() noexcept;

    /// Writes @p text (sanitised: see sanitize.hpp) from cell (x, y) to the right in @p style, using at most
    /// @p max_columns cells and never passing the frame's right edge. Code points are taken in order:
    /// - one of width 1 fills the next cell; one of width 2 fills the next cell (width 2) and the one after it
    ///   (a continuation), and only if both are within the limit — otherwise writing stops;
    /// - one of width 0 is appended to the bytes of the cell this call wrote last, if those bytes have room
    ///   (kCellBytes); otherwise, or before any cell was written, it is dropped.
    /// Writing over half of a 2-cell character blanks its other half. Nothing is written if (x, y) is outside
    /// the frame. No ellipsis is added: cut texts with fit() first.
    /// @return the number of cells written.
    std::uint32_t put(std::uint32_t x, std::uint32_t y, std::string_view text, Style style,
                      std::uint32_t max_columns) noexcept;

    /// @pre x < size().columns and y < size().rows
    [[nodiscard]] const Cell& at(std::uint32_t x, std::uint32_t y) const noexcept;

    /// The text of row @p y: the bytes of its cells from left to right, continuations skipped (so every row of
    /// a blank frame is size().columns spaces). For tests and for the GUI.
    /// @pre y < size().rows
    [[nodiscard]] std::string row_text(std::uint32_t y) const noexcept;

private:
    Size size_{};
    std::vector<Cell> cells_;  // Row by row.
};

/// The level rows' widest form, for names @p name_width cells wide: name, count, time and at least 8 cells of
/// message (name_width + 1 + kCountWidth + 1 + kTimeOfDayWidth + 1 + 8).
[[nodiscard]] constexpr std::uint32_t level_row_full_columns(const std::size_t name_width) noexcept {
    return takt::saturating_narrow<std::uint32_t>(name_width + 1U + kCountWidth + 1U + kTimeOfDayWidth + 1U + 8U);
}
/// The level rows' middle form: name, count and the message (name_width + 1 + kCountWidth + 1).
[[nodiscard]] constexpr std::uint32_t level_row_short_columns(const std::size_t name_width) noexcept {
    return takt::saturating_narrow<std::uint32_t>(name_width + 1U + kCountWidth + 1U);
}
/// Both for the built-in levels' names (kLevelNameWidth).
inline constexpr std::uint32_t kLevelRowFullColumns{level_row_full_columns(kLevelNameWidth)};
inline constexpr std::uint32_t kLevelRowShortColumns{level_row_short_columns(kLevelNameWidth)};

/// The notice of a too small screen.
inline constexpr std::string_view kTooSmallText{"terminal too small"};

/// Fewest cells the separator's note (ComposeOptions::note) is drawn in.
inline constexpr std::uint32_t kMinNoteCells{8U};

struct ComposeOptions final {
    /// The local time zone's offset, for the times shown (wall_clock.hpp, local_utc_offset_minutes()).
    std::int32_t utc_offset_minutes{0};
    /// Whether log lines start with their time of day.
    bool show_time{true};
    /// A short state shown on the separator (the console's autosave, terminal/view.hpp); empty for none. It must be
    /// sanitised text (text/sanitize.hpp).
    std::string_view note{nullptr, 0U};
    /// The note is an error: drawn in level_style(kError) instead of kDimStyle.
    bool note_error{false};
    /// The lines the logs show (view/log_view.hpp), last updated with the store and unchanged since; nullptr for
    /// every line of the store.
    const FilteredLines* lines{nullptr};
    /// The logs show the lines before this position of `lines` (or of the store): past the end, the newest ones;
    /// less, the logs are scrolled back.
    std::size_t lines_end{SIZE_MAX};
    /// A text marked where it occurs (find_text(), with mark_case) in the messages and columns shown, in
    /// kMarkStyle; empty for none. It must be sanitised text.
    std::string_view mark{nullptr, 0U};
    bool mark_case{false};
    /// When has_current, the line whose number (FilteredLines::number()) is `current` has its marks in
    /// kCurrentMarkStyle instead (the current match of a search).
    bool has_current{false};
    std::uint64_t current{0U};
    /// When not empty, the logs' last row shows it (a status or a prompt) in kStatusStyle, cut with fit() and
    /// padded with spaces to the width, and the lines use the rows above it. It must be sanitised text.
    std::string_view status{nullptr, 0U};
};

/// Draws a screen into @p frame. @p frame must already have the size the layout was made for; it is cleared
/// first. Texts are cut with fit() (so a cut text ends in "…") unless said otherwise. With `put(x, y, t, s, n)`
/// meaning Frame::put():
///
/// - **too_small:** kTooSmallText, cut with fit() to the frame's width, at (0, 0) in kPlainStyle; nothing else.
/// - **Banner** (when layout.banner is not empty): line i of @p banner at (banner.x, banner.y + i) in kPlainStyle,
///   at most banner.columns cells, for i < min(banner.rows, number of lines).
/// The levels are the store's (L = store.levels(), level_set.hpp), and N = L.name_width() — 5 for the built-in
/// levels, which gives the columns 6, 14 and 27 below.
/// - **Level rows:** row i (0 ≤ i < levels.rows) shows level v = L.at(first_level + i) with its summary s at
///   y = levels.y + i, from x = levels.x, in w = levels.columns cells:
///   - the name L.name(v) in L.info(v).style, or in kDimStyle when s.count == 0;
///   - if w ≥ level_row_full_columns(N): from column N + 1 the count (format_count(), right-aligned in kCountWidth
///     cells), from column N + 9 the time (format_time_of_day(s.latest_unix_ms, offset), or kNoTime when
///     !s.has_latest), from column N + 22 the latest text cut with fit() to the cells left;
///   - else if w ≥ level_row_short_columns(N): the count as above, and from column N + 9 the latest text cut to
///     the cells left;
///   - else: the name and, from column N + 1, the count, each written with put() limited to what is left of w
///     (no ellipsis).
///   Columns are relative to levels.x. The count is bold when s.count > 0; the count and time are in kDimStyle
///   when s.count == 0, else plain; the latest text is in L.message_style(v).
/// - **Separator:** "─" (U+2500) in every cell of the separator row, in kDimStyle. When store.dropped() > 0, the
///   label " dropped N " (N = format_count(dropped)) is written over it in level_style(kWarn), ending 2 cells
///   before the right edge — only if the label is at most columns - 4 cells; otherwise it is left out.
///   When options.note is not empty, " <note> " is written over it from its third cell (x = separator.x + 2), the
///   note cut with fit() to the cells before the dropped label less one (or before the last 2 cells when there is
///   no label), less its 2 spaces; in level_style(kError) when options.note_error, else kDimStyle. It is left out
///   when fewer than kMinNoteCells cells are left for the note's text.
/// - **Status:** when options.status is not empty and logs.rows > 0, the last row of logs, as ComposeOptions::status
///   says; the lines below then use logs.rows - 1 rows.
/// - **Logs:** with T the lines to show (options.lines' size, or store.size()) and e = min(options.lines_end, T),
///   the n = min(rows, e) lines before position e, oldest at the top, the last on the last row left for them
///   (rows above them stay blank). Each line from x = 0: if show_time, its time of day in kDimStyle and
///   a space; the level's name L.name() in L.info().style, padded with plain spaces to N, and a space; the
///   text in L.message_style(), cut with fit() to the cells left. When the width runs out earlier, each field is
///   written with put() limited to what is left (no ellipsis). Where options.mark occurs in a column's fitted value
///   or the fitted text, those cells are in kMarkStyle (kCurrentMarkStyle on the current line).
/// @return kOk; kInvalidArgument if @p frame's size differs from the screen of @p layout — that is, if any
///         non-empty rectangle of @p layout passes the frame's edges.
[[nodiscard]] takt::Status compose_frame(const LogStore& store, const Banner& banner, const Layout& layout,
                                         const ComposeOptions& options, Frame& frame) noexcept;

/// How colours are written.
enum class ColorMode : std::uint8_t {
    kNone,    ///< No SGR sequences at all (NO_COLOR, --no-color, or a terminal without colours).
    kAnsi16,  ///< SGR with the 16 ANSI colours, bold and dim.
};

struct EncodeOptions final {
    ColorMode color{ColorMode::kAnsi16};
    /// Starts with "\x1b[2J" (clear the screen); the view sets it on the first frame and after a resize.
    bool clear_screen{false};
};

/// Writes @p frame to @p out (cleared first) as one string for the terminal:
/// - "\x1b[2J" first when options.clear_screen;
/// - for each row y: "\x1b[<y+1>;1H" (move to its first column), then the bytes of each cell that is not a
///   continuation, left to right;
/// - with kAnsi16: before the row's first cell, and before every cell whose style differs from the cell written
///   before it, the SGR sequence of its style: "\x1b[0", then ";1" if bold, ";2" if dim, ";<f>" if the
///   foreground is not kDefault, ";<b>" if the background is not kDefault (codes: style.hpp), then "m"; and
///   "\x1b[0m" after the row's last cell.
/// Example: a 3 × 1 frame with "a" in red foreground, then "b", then a blank → kAnsi16:
/// "\x1b[1;1H\x1b[0;31ma\x1b[0mb \x1b[0m"; kNone: "\x1b[1;1Hab ".
void encode_frame(const Frame& frame, const EncodeOptions& options, std::string& out) noexcept;

}  // namespace logw

#endif  // LOGW_VIEW_FRAME_HPP
