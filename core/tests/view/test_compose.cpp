#include "logw/log/columns.hpp"
#include "logw/view/frame.hpp"
#include "test_framework.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// The level rows' forms are sums of their fields' widths (frame.hpp).
static_assert(logw::kLevelRowShortColumns == logw::kLevelNameWidth + 1U + logw::kCountWidth + 1U,
              "short form: name, count");
static_assert(logw::kLevelRowFullColumns == logw::kLevelRowShortColumns + logw::kTimeOfDayWidth + 1U + 8U,
              "full form: name, count, time, 8 cells of message");

namespace {

constexpr std::string_view kEllipsis{"\xe2\x80\xa6"};
constexpr std::string_view kSeparator{"\xe2\x94\x80"};

void init_store(logw::LogStore& store) {
    REQUIRE(store.init(logw::StoreConfig{10U, 1024U}) == takt::Status::kOk);
}

void resize_frame(logw::Frame& frame, const logw::Size screen) {
    REQUIRE(frame.resize(screen) == takt::Status::kOk);
}

[[nodiscard]] logw::Layout make_layout(const logw::Size screen, const logw::Size banner = logw::Size{}) noexcept {
    return logw::layout(logw::LayoutInput{screen, banner, 3U});
}

void require_compose(const logw::LogStore& store, const logw::Banner& banner, const logw::Layout& layout,
                     const logw::ComposeOptions& options, logw::Frame& frame) {
    REQUIRE(logw::compose_frame(store, banner, layout, options, frame) == takt::Status::kOk);
}

[[nodiscard]] std::string pad(const std::string_view text, const std::size_t columns) {
    std::string result{text};
    if (result.size() < columns) {
        result.append(columns - result.size(), ' ');
    }
    return result;
}

[[nodiscard]] std::string repeat(const std::string_view text, const std::size_t count) {
    std::string result{};
    result.reserve(text.size() * count);
    for (std::size_t i{0U}; i < count; ++i) {
        result.append(text);
    }
    return result;
}

void check_blank_row(const logw::Frame& frame, const std::uint32_t y, const std::size_t columns) {
    CHECK(frame.row_text(y) == std::string(columns, ' '));
}

}  // namespace

// Scenario A: the whole frame at 60 x 12 without a banner, and the styles of its fields.
TEST_CASE(compose_whole_frame_without_banner) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "ready");
    store.add(logw::Level::kError, 1000, "disk full");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 12U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    CHECK(layout.levels.columns == 60U);
    CHECK(layout.levels.rows == 6U);
    CHECK(layout.first_level == 0U);
    CHECK(layout.separator.y == 6U);
    CHECK(layout.logs.y == 7U);
    CHECK(layout.logs.rows == 5U);

    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    CHECK(frame.row_text(0U) == pad("TRACE       0 --:--:--.---", 60U));
    CHECK(frame.row_text(1U) == pad("DEBUG       0 --:--:--.---", 60U));
    CHECK(frame.row_text(2U) == pad("INFO        1 00:00:00.000 ready", 60U));
    CHECK(frame.row_text(3U) == pad("WARN        0 --:--:--.---", 60U));
    CHECK(frame.row_text(4U) == pad("ERROR       1 00:00:01.000 disk full", 60U));
    CHECK(frame.row_text(5U) == pad("FATAL       0 --:--:--.---", 60U));
    CHECK(frame.row_text(6U) == repeat(kSeparator, 60U));
    check_blank_row(frame, 7U, 60U);
    check_blank_row(frame, 8U, 60U);
    check_blank_row(frame, 9U, 60U);
    CHECK(frame.row_text(10U) == pad("00:00:00.000 INFO  ready", 60U));
    CHECK(frame.row_text(11U) == pad("00:00:01.000 ERROR disk full", 60U));

    CHECK(frame.at(0U, 0U).style == logw::kDimStyle);
    CHECK(frame.at(0U, 2U).style == logw::level_style(logw::Level::kInfo));
    CHECK(frame.at(12U, 2U).style.bold);
    CHECK(frame.at(12U, 0U).style == logw::kDimStyle);
    CHECK(frame.at(27U, 4U).style == logw::message_style(logw::Level::kError));
    CHECK(frame.at(0U, 6U).style == logw::kDimStyle);
    CHECK(frame.at(0U, 11U).style == logw::kDimStyle);
    CHECK(frame.at(13U, 11U).style == logw::level_style(logw::Level::kError));
    CHECK(frame.at(19U, 11U).style == logw::message_style(logw::Level::kError));
    CHECK(frame.at(13U, 10U).style == logw::level_style(logw::Level::kInfo));
    CHECK(frame.at(17U, 10U).style == logw::kPlainStyle);
}

// Scenario B: the dropped count's label over the separator.
TEST_CASE(compose_separator_dropped_label) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "ready");
    store.add(logw::Level::kError, 1000, "disk full");
    store.set_dropped(5U);

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 12U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    CHECK(frame.row_text(6U) == repeat(kSeparator, 47U) + " dropped 5 " + repeat(kSeparator, 2U));
    CHECK(frame.at(47U, 6U).style == logw::level_style(logw::Level::kWarn));
    CHECK(frame.at(58U, 6U).style == logw::kDimStyle);
}

// Scenario C: the middle level-row form at 20 columns, and the cut message in the logs.
TEST_CASE(compose_middle_level_row_and_cut_message) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "ready now");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{20U, 12U});
    const logw::Layout layout{make_layout(logw::Size{20U, 12U})};
    CHECK(layout.levels.columns == 20U);
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    CHECK(frame.row_text(2U) == std::string{"INFO        1 ready"} + std::string{kEllipsis});
    CHECK(frame.row_text(0U) == pad("TRACE       0", 20U));
    CHECK(frame.row_text(11U) == std::string{"00:00:00.000 INFO  "} + std::string{kEllipsis});
}

// Scenario D: no time of day in the logs when show_time is false.
TEST_CASE(compose_logs_without_time) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "ready");
    store.add(logw::Level::kError, 1000, "disk full");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 12U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, false}, frame);

    CHECK(frame.row_text(10U) == pad("INFO  ready", 60U));
    CHECK(frame.row_text(11U) == pad("ERROR disk full", 60U));
}

// Scenario E: more lines than log rows show the newest, oldest at the top.
TEST_CASE(compose_logs_show_the_newest_lines) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "l1");
    store.add(logw::Level::kInfo, 0, "l2");
    store.add(logw::Level::kInfo, 0, "l3");
    store.add(logw::Level::kInfo, 0, "l4");
    store.add(logw::Level::kInfo, 0, "l5");
    store.add(logw::Level::kInfo, 0, "l6");
    store.add(logw::Level::kInfo, 0, "l7");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 12U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    for (std::uint32_t i{0U}; i < 5U; ++i) {
        const std::string line{"00:00:00.000 INFO  l" + std::to_string(i + 3U)};
        CHECK(frame.row_text(7U + i) == pad(line, 60U));
    }
}

// Scenario F: a small banner left of the level rows.
TEST_CASE(compose_banner_side_by_side) {
    // A Banner is plain data, so the test makes the one it needs.
    logw::Banner banner{};
    banner.lines = {"AB", "CD"};
    banner.columns = 2U;

    logw::LogStore store{};
    init_store(store);

    logw::Frame frame{};
    resize_frame(frame, logw::Size{120U, 12U});
    const logw::Layout layout{make_layout(logw::Size{120U, 12U}, banner.size())};
    CHECK(layout.side_by_side);
    CHECK(layout.banner.x == 0U);
    CHECK(layout.levels.x == 4U);
    CHECK(layout.levels.columns == 116U);
    require_compose(store, banner, layout, logw::ComposeOptions{0, true}, frame);

    CHECK(frame.row_text(0U) == pad("AB  TRACE       0 --:--:--.---", 120U));
    CHECK(frame.row_text(1U) == pad("CD  DEBUG       0 --:--:--.---", 120U));
    CHECK(frame.row_text(2U) == pad("    INFO        0 --:--:--.---", 120U));
    CHECK(frame.row_text(0U).size() == 120U);
    CHECK(frame.row_text(1U).size() == 120U);
    CHECK(frame.row_text(2U).size() == 120U);
}

// Scenario G: a banner above the level rows, centred.
TEST_CASE(compose_banner_stacked) {
    // A Banner is plain data, so the test makes the one it needs.
    logw::Banner banner{};
    banner.lines = {std::string(30U, 'x'), std::string(30U, 'x')};
    banner.columns = 30U;

    logw::LogStore store{};
    init_store(store);

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 14U});
    const logw::Layout layout{make_layout(logw::Size{60U, 14U}, banner.size())};
    CHECK(!layout.side_by_side);
    CHECK(layout.banner.x == 15U);
    CHECK(layout.levels.y == 2U);
    CHECK(layout.separator.y == 8U);
    require_compose(store, banner, layout, logw::ComposeOptions{0, true}, frame);

    const std::string centred{std::string(15U, ' ') + std::string(30U, 'x') + std::string(15U, ' ')};
    CHECK(frame.row_text(0U) == centred);
    CHECK(frame.row_text(1U) == centred);
    CHECK(frame.row_text(2U) == pad("TRACE       0 --:--:--.---", 60U));
    CHECK(frame.row_text(8U) == repeat(kSeparator, 60U));
}

// Scenario H: the too-small notice, cut when the frame is narrower than it.
TEST_CASE(compose_too_small_notice) {
    logw::LogStore store{};
    init_store(store);

    logw::Frame narrow{};
    resize_frame(narrow, logw::Size{19U, 3U});
    const logw::Layout narrow_layout{make_layout(logw::Size{19U, 3U})};
    CHECK(narrow_layout.too_small);
    require_compose(store, logw::Banner{}, narrow_layout, logw::ComposeOptions{0, true}, narrow);
    CHECK(narrow.row_text(0U) == pad("terminal too small", 19U));
    check_blank_row(narrow, 1U, 19U);
    check_blank_row(narrow, 2U, 19U);

    logw::Frame tiny{};
    resize_frame(tiny, logw::Size{10U, 2U});
    const logw::Layout tiny_layout{make_layout(logw::Size{10U, 2U})};
    CHECK(tiny_layout.too_small);
    require_compose(store, logw::Banner{}, tiny_layout, logw::ComposeOptions{0, true}, tiny);
    CHECK(tiny.row_text(0U) == std::string{"terminal "} + std::string{kEllipsis});
    check_blank_row(tiny, 1U, 10U);
}

// Scenario I: a hand-made layout for the narrowest level-row form.
TEST_CASE(compose_narrowest_level_row) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "x");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{10U, 6U});
    logw::Layout layout{};
    layout.levels = logw::Rect{0U, 0U, 10U, 6U};
    layout.first_level = 0U;
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    CHECK(frame.row_text(2U) == "INFO      ");
}

// Scenario J: a layout whose rectangles pass the frame's edge.
TEST_CASE(compose_rejects_a_layout_larger_than_the_frame) {
    logw::LogStore store{};
    init_store(store);

    logw::Frame frame{};
    resize_frame(frame, logw::Size{50U, 10U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    CHECK(logw::compose_frame(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame) ==
          takt::Status::kInvalidArgument);
}

// Scenario K: a wide character takes two cells in a log line.
TEST_CASE(compose_wide_character_in_a_message) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "\xe6\x97\xa5");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 12U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    // frame.hpp: the newest line is on the last row of the logs, as the one-line store of scenario C shows.
    CHECK(frame.row_text(11U) == std::string{"00:00:00.000 INFO  \xe6\x97\xa5"} + std::string(39U, ' '));
    CHECK(frame.at(19U, 11U).width == 2U);
    CHECK(frame.at(20U, 11U).width == 0U);
}

// A screen with no header: the logs start at the top and the newest is on the last row.
TEST_CASE(compose_no_header_logs_from_the_top) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "a");
    store.add(logw::Level::kError, 1000, "b");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 4U});
    const logw::Layout layout{make_layout(logw::Size{60U, 4U})};
    CHECK(layout.levels.empty());
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    check_blank_row(frame, 0U, 60U);
    check_blank_row(frame, 1U, 60U);
    CHECK(frame.row_text(2U) == pad("00:00:00.000 INFO  a", 60U));
    CHECK(frame.row_text(3U) == pad("00:00:01.000 ERROR b", 60U));
}

// The dropped label is left out when it does not leave two separator cells on each side.
TEST_CASE(compose_dropped_label_left_out_when_too_wide) {
    logw::LogStore store{};
    init_store(store);
    store.set_dropped(5U);

    logw::Frame frame{};
    resize_frame(frame, logw::Size{10U, 1U});
    logw::Layout layout{};
    layout.separator = logw::Rect{0U, 0U, 10U, 1U};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    CHECK(frame.row_text(0U) == repeat(kSeparator, 10U));
}

TEST_CASE(compose_separator_note) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "ready");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 12U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true, "autosave: 5 lines saved", false},
                    frame);

    CHECK(frame.row_text(6U) == repeat(kSeparator, 2U) + " autosave: 5 lines saved " + repeat(kSeparator, 33U));
    CHECK(frame.at(3U, 6U).style == logw::kDimStyle);
}

TEST_CASE(compose_separator_note_cut_before_the_dropped_label) {
    logw::LogStore store{};
    init_store(store);
    store.set_dropped(5U);

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 12U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    const std::string note{"autosave stopped (not found): " + std::string(40U, 'x')};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true, note, true}, frame);

    // 42 cells for the text (60 less 2 at the start, 2 spaces, the dropped label and its 3 separator cells).
    CHECK(frame.row_text(6U) == repeat(kSeparator, 2U) + " " + note.substr(0U, 41U) + std::string{kEllipsis} + " " +
                                    std::string{kSeparator} + " dropped 5 " + repeat(kSeparator, 2U));
    CHECK(frame.at(3U, 6U).style == logw::level_style(logw::Level::kError));
    CHECK(frame.at(47U, 6U).style == logw::level_style(logw::Level::kWarn));
}

TEST_CASE(compose_separator_note_left_out_when_too_narrow) {
    logw::LogStore store{};
    init_store(store);
    logw::Layout layout{};
    // 14 columns leave the note kMinNoteCells = 8 cells: drawn, cut.
    logw::Frame frame{};
    resize_frame(frame, logw::Size{14U, 1U});
    layout.separator = logw::Rect{0U, 0U, 14U, 1U};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true, "abcdefghij", false}, frame);
    CHECK(frame.row_text(0U) ==
          repeat(kSeparator, 2U) + " abcdefg" + std::string{kEllipsis} + " " + repeat(kSeparator, 2U));
    // 13 columns leave 7: left out.
    logw::Frame narrow{};
    resize_frame(narrow, logw::Size{13U, 1U});
    layout.separator = logw::Rect{0U, 0U, 13U, 1U};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true, "abcdefghij", false}, narrow);
    CHECK(narrow.row_text(0U) == repeat(kSeparator, 13U));
}

// The full form's smallest width: exactly kLevelRowFullColumns.
TEST_CASE(compose_full_level_row_boundary) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "m");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{logw::kLevelRowFullColumns, 1U});
    logw::Layout layout{};
    layout.levels = logw::Rect{0U, 0U, logw::kLevelRowFullColumns, 1U};
    layout.first_level = 2U;
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    CHECK(frame.row_text(0U) == pad("INFO        1 00:00:00.000 m", logw::kLevelRowFullColumns));
}

// The middle form's smallest width: exactly kLevelRowShortColumns, so no message cell is left.
TEST_CASE(compose_middle_level_row_boundary) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "abcdefgh");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{logw::kLevelRowShortColumns, 1U});
    logw::Layout layout{};
    layout.levels = logw::Rect{0U, 0U, logw::kLevelRowShortColumns, 1U};
    layout.first_level = 2U;
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, true}, frame);

    CHECK(frame.row_text(0U) == pad("INFO        1", logw::kLevelRowShortColumns));
}

TEST_CASE(compose_logs_with_columns) {
    logw::LogStore store{};
    init_store(store);
    store.set_columns({"object", "thread", "unused"});
    logw::ColumnViews columns{};
    columns[0U] = "Motor";
    columns[1U] = "w1";
    store.add(logw::Level::kInfo, 0, "ready", columns);
    columns[0U] = "Bus";
    columns[1U] = "worker-22";
    store.add(logw::Level::kWarn, 1000, "slow", columns);
    store.add(logw::Level::kError, 2000, "plain");

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 12U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, false}, frame);

    // object 5 cells, thread 9; the third column has no value yet and is left out.
    CHECK(frame.row_text(9U) == pad("INFO  Motor w1        ready", 60U));
    CHECK(frame.row_text(10U) == pad("WARN  Bus   worker-22 slow", 60U));
    CHECK(frame.row_text(11U) == pad("ERROR                 plain", 60U));
}

TEST_CASE(compose_logs_column_cut_to_its_widest) {
    logw::LogStore store{};
    init_store(store);
    store.set_columns({"object"});
    logw::ColumnViews columns{};
    columns[0U] = std::string_view{"abcdefghijklmnopqrstuvwxyz0123456789"};
    store.add(logw::Level::kInfo, 0, "m", columns);

    logw::Frame frame{};
    resize_frame(frame, logw::Size{60U, 12U});
    const logw::Layout layout{make_layout(logw::Size{60U, 12U})};
    require_compose(store, logw::Banner{}, layout, logw::ComposeOptions{0, false}, frame);
    CHECK(frame.row_text(11U) ==
          pad(std::string{"INFO  abcdefghijklmnopqrstuvwxyz01234"} + std::string{kEllipsis} + " m", 60U + 2U));
}

// The logs of a filter (ComposeOptions::lines), scrolled back (lines_end), with marks and a status row.
TEST_CASE(compose_filtered_lines_scrolled_with_marks_and_status) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "alpha disk");
    store.add(logw::Level::kWarn, 0, "beta");
    store.add(logw::Level::kInfo, 0, "gamma disk DISK");
    store.add(logw::Level::kError, 0, "delta disk");
    logw::LogFilter filter{};
    filter.text = "disk";
    logw::FilteredLines lines{};
    lines.update(store, filter);
    REQUIRE(lines.size() == 3U);  // alpha, gamma, delta: numbers 0, 2, 3.

    const logw::Size screen{40U, 10U};
    logw::Frame frame{};
    resize_frame(frame, screen);
    const logw::Layout layout{make_layout(screen)};
    REQUIRE(layout.logs.rows == 3U);  // Rows 7, 8, 9.

    logw::ComposeOptions options{0, false};
    options.lines = &lines;
    options.lines_end = 2U;  // Scrolled back: alpha and gamma, not delta.
    options.mark = "disk";
    options.has_current = true;
    options.current = 2U;  // gamma.
    options.status = "search: 2/3";
    require_compose(store, logw::Banner{}, layout, options, frame);

    CHECK(frame.row_text(7U) == pad("INFO  alpha disk", 40U));
    CHECK(frame.row_text(8U) == pad("INFO  gamma disk DISK", 40U));
    CHECK(frame.row_text(9U) == pad("search: 2/3", 40U));
    // The marks: alpha's in kMarkStyle, gamma's (the current line) in kCurrentMarkStyle, both of its cases.
    CHECK(frame.at(12U, 7U).style == logw::kMarkStyle);
    CHECK(frame.at(15U, 7U).style == logw::kMarkStyle);
    CHECK(frame.at(11U, 7U).style == logw::kPlainStyle);
    CHECK(frame.at(12U, 8U).style == logw::kCurrentMarkStyle);
    CHECK(frame.at(17U, 8U).style == logw::kCurrentMarkStyle);
    CHECK(frame.at(16U, 8U).style == logw::kPlainStyle);
    CHECK(frame.at(0U, 9U).style == logw::kStatusStyle);
    CHECK(frame.at(39U, 9U).style == logw::kStatusStyle);

    // With match_case, only the lower-case "disk" is marked.
    options.mark_case = true;
    require_compose(store, logw::Banner{}, layout, options, frame);
    CHECK(frame.at(12U, 8U).style == logw::kCurrentMarkStyle);
    CHECK(frame.at(17U, 8U).style == logw::kPlainStyle);

    // No status, past the end: the newest three of the filter.
    options.status = std::string_view{};
    options.lines_end = SIZE_MAX;
    options.mark = std::string_view{};
    require_compose(store, logw::Banner{}, layout, options, frame);
    CHECK(frame.row_text(7U) == pad("INFO  alpha disk", 40U));
    CHECK(frame.row_text(8U) == pad("INFO  gamma disk DISK", 40U));
    CHECK(frame.row_text(9U) == pad("ERROR delta disk", 40U));
    CHECK(frame.at(12U, 7U).style == logw::kPlainStyle);
}

// A mark cut by the width is marked as far as it shows; a status longer than the row ends in an ellipsis.
TEST_CASE(compose_marks_and_status_at_the_edge) {
    logw::LogStore store{};
    init_store(store);
    store.add(logw::Level::kInfo, 0, "abcdefghijklmnopqrst");
    const logw::Size screen{20U, 10U};
    logw::Frame frame{};
    resize_frame(frame, screen);
    const logw::Layout layout{make_layout(screen)};
    REQUIRE(!layout.too_small);
    REQUIRE(layout.logs.y == 7U);
    logw::ComposeOptions options{0, false};
    options.mark = "nopq";
    options.status = "a status longer than the row";
    require_compose(store, logw::Banner{}, layout, options, frame);
    // "INFO  " then 14 cells: "abcdefghijklm…": the fitted text holds no "nopq", so nothing is marked.
    CHECK(frame.row_text(8U) == "INFO  abcdefghijklm" + std::string{kEllipsis});
    CHECK(frame.at(18U, 8U).style == logw::kPlainStyle);
    CHECK(frame.row_text(9U) == "a status longer tha" + std::string{kEllipsis});
    options.mark = "klm";
    require_compose(store, logw::Banner{}, layout, options, frame);
    CHECK(frame.at(16U, 8U).style == logw::kMarkStyle);
    CHECK(frame.at(18U, 8U).style == logw::kMarkStyle);
    CHECK(frame.at(15U, 8U).style == logw::kPlainStyle);
    CHECK(frame.at(19U, 8U).style == logw::kPlainStyle);
}
