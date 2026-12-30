#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/columns.hpp"
#include "logw/log/store.hpp"
#include "logw/terminal/browse.hpp"
#include "logw/terminal/keys.hpp"
#include "logw/view/frame.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

/// A store of 20 lines: "line <i>", every fifth ("line 0", "line 5", …) also with "disk"; levels in turn TRACE,
/// DEBUG, INFO, WARN.
void fill(logw::LogStore& store) {
    REQUIRE(store.init(logw::StoreConfig{100U, 256U}) == takt::Status::kOk);
    for (std::size_t i{0U}; i < 20U; ++i) {
        const auto level{static_cast<logw::Level>(i % 4U)};
        const std::string text{"line " + std::to_string(i) + (((i % 5U) == 0U) ? " disk" : "")};
        store.add(level, static_cast<std::int64_t>(i) * 1000, text);
    }
}

/// Gives @p browser the keys of @p bytes (as a POSIX terminal sends them); true if one of them quit.
bool press(logw::LogBrowser& browser, const logw::LogStore& store, const std::string_view bytes) {
    // In reads of at most 32 bytes, as a terminal may give them (fewer keys than the queue holds).
    constexpr std::size_t kRead{32U};
    bool quit{false};
    for (std::size_t at{0U}; at < bytes.size(); at += kRead) {
        logw::KeyQueue queue{};
        logw::decode_terminal_input(bytes.substr(at, kRead), queue);
        logw::Key key{};
        while (queue.pop(key)) {
            browser.handle_key(key, store, 0, quit);
            browser.update(store);
        }
    }
    return quit;
}

/// update() and compose() for logs of @p rows rows.
logw::ComposeOptions frame_options(logw::LogBrowser& browser, const logw::LogStore& store, const std::uint32_t rows) {
    browser.update(store);
    logw::ComposeOptions options{};
    browser.compose(store, rows, options);
    return options;
}

std::string file_text(const std::string& path) {
    std::vector<std::uint8_t> buffer(65536U);
    const takt::Result<std::size_t> count{
        takt::read_file(path.c_str(), takt::Span<std::uint8_t>{buffer.data(), buffer.size()})};
    return count.has_value() ? std::string{reinterpret_cast<const char*>(buffer.data()), count.value()} : std::string{};
}

std::size_t line_count(const std::string& text) {
    std::size_t count{0U};
    for (const char character : text) {
        count += (character == '\n') ? 1U : 0U;
    }
    return count;
}

}  // namespace

TEST_CASE(browse_starts_following_every_line_without_a_status) {
    logw::LogStore store{};
    fill(store);
    logw::LogBrowser browser{};
    browser.configure(logw::BrowseSettings{});
    const logw::ComposeOptions options{frame_options(browser, store, 5U)};
    CHECK(options.lines == &browser.shown());
    CHECK(browser.shown().size() == 20U);
    CHECK(options.lines_end == 20U);
    CHECK(options.status.empty());
    CHECK(options.mark.empty());
    CHECK(browser.following());
}

TEST_CASE(browse_search_marks_and_goes_through_the_matches) {
    logw::LogStore store{};
    fill(store);
    logw::LogBrowser browser{};
    browser.configure(logw::BrowseSettings{});
    static_cast<void>(frame_options(browser, store, 6U));
    CHECK(!press(browser, store, "/disk"));
    CHECK(browser.prompt() == logw::PromptKind::kSearch);
    CHECK(browser.prompt_text() == "disk");
    logw::ComposeOptions options{frame_options(browser, store, 6U)};
    CHECK(options.status == "search: disk\xE2\x96\x88");
    CHECK(!press(browser, store, "\r"));
    CHECK(browser.prompt() == logw::PromptKind::kNone);
    CHECK(browser.matches().size() == 4U);  // Lines 0, 5, 10, 15.
    CHECK(browser.has_match());
    CHECK(browser.current_match() == 15U);  // The newest first.
    CHECK(!browser.following());            // Held in the middle of the lines' rows.
    options = frame_options(browser, store, 6U);
    CHECK(options.mark == "disk");
    CHECK(options.has_current);
    CHECK(options.current == 15U);
    CHECK(options.status.substr(0U, 20U) == "search \"disk\": 4/4  ");
    // 5 rows for the lines (the status takes one): line 15 at the middle, so the last shown is line 17.
    CHECK(options.lines_end == 18U);

    CHECK(!press(browser, store, "n"));
    CHECK(browser.current_match() == 10U);
    CHECK(!press(browser, store, "nnn"));  // 5, 0, then round to the newest.
    CHECK(browser.current_match() == 15U);
    CHECK(!press(browser, store, "N"));  // After the newest: the oldest.
    CHECK(browser.current_match() == 0U);
    options = frame_options(browser, store, 6U);
    CHECK(options.lines_end == 5U);  // Line 0 cannot be in the middle: the first rows are shown.

    // Esc clears the search.
    CHECK(!press(browser, store, "\x1b"));
    options = frame_options(browser, store, 6U);
    CHECK(browser.search().empty());
    CHECK(options.mark.empty());
    CHECK(!browser.has_match());
}

TEST_CASE(browse_filter_shows_only_the_matches) {
    logw::LogStore store{};
    fill(store);
    logw::LogBrowser browser{};
    browser.configure(logw::BrowseSettings{});
    CHECK(!press(browser, store, "f"));
    CHECK(browser.message().substr(0U, 2U) == "f ");  // No search yet.
    CHECK(!press(browser, store, "/DISK\rf"));
    static_cast<void>(frame_options(browser, store, 6U));
    CHECK(browser.shown().size() == 4U);
    CHECK(browser.filter().text == "DISK");
    // Match case: no line has "DISK".
    CHECK(!press(browser, store, "c"));
    static_cast<void>(frame_options(browser, store, 6U));
    CHECK(browser.shown().size() == 0U);
    CHECK(!browser.has_match());
    CHECK(!press(browser, store, "cf"));
    static_cast<void>(frame_options(browser, store, 6U));
    CHECK(browser.shown().size() == 20U);
}

TEST_CASE(browse_levels_hidden_and_shown_by_digits) {
    logw::LogStore store{};
    fill(store);
    logw::LogBrowser browser{};
    browser.configure(logw::BrowseSettings{});
    CHECK(!press(browser, store, "12"));  // TRACE and DEBUG.
    logw::ComposeOptions options{frame_options(browser, store, 6U)};
    CHECK(browser.shown().size() == 10U);
    CHECK(options.status.substr(0U, 25U) == "levels off: TRACE, DEBUG ");
    CHECK(!press(browser, store, "2"));
    static_cast<void>(frame_options(browser, store, 6U));
    CHECK(browser.shown().size() == 15U);
    CHECK(!press(browser, store, "9"));  // Six levels: no ninth.
    CHECK(browser.message().substr(0U, 10U) == "no level 9");
    CHECK(!press(browser, store, "0"));
    options = frame_options(browser, store, 6U);
    CHECK(browser.shown().size() == 20U);
    CHECK(options.status.empty());
}

TEST_CASE(browse_filter_out_words_and_undo) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{100U, 256U}) == takt::Status::kOk);
    store.set_columns(std::vector<std::string>{"object"});
    logw::ColumnViews motor{};
    motor[0U] = "motor";
    logw::ColumnViews pump{};
    pump[0U] = "pump";
    store.add(logw::Level::kInfo, 0, "pump started", motor);
    store.add(logw::Level::kInfo, 0, "motor started", pump);
    store.add(logw::Level::kInfo, 0, "idle", pump);
    logw::LogBrowser browser{};
    browser.configure(logw::BrowseSettings{});
    // "pump" in the column "object": Tab goes anywhere -> the message -> object.
    CHECK(!press(browser, store, "xpump\t"));
    logw::ComposeOptions options{frame_options(browser, store, 6U)};
    CHECK(options.status.substr(0U, 23U) == "filter out, in the mess");
    CHECK(!press(browser, store, "\t"));
    options = frame_options(browser, store, 6U);
    CHECK(options.status.substr(0U, 21U) == "filter out, in object");
    CHECK(!press(browser, store, "\r"));
    options = frame_options(browser, store, 6U);
    REQUIRE(browser.filter().out.size() == 1U);
    CHECK(browser.filter().out[0U].field == logw::FilterField::kColumn);
    CHECK(browser.filter().out[0U].column == 0U);
    CHECK(browser.shown().size() == 1U);  // "pump started", whose object is motor.
    CHECK(options.status.substr(0U, 23U) == "hiding \"pump\" in object");
    // q is typed in a prompt, not a quit; Backspace and Esc.
    CHECK(!press(browser, store, "xq\x7f\x1b"));
    CHECK(browser.prompt() == logw::PromptKind::kNone);
    CHECK(browser.filter().out.size() == 1U);
    CHECK(!press(browser, store, "X"));
    static_cast<void>(frame_options(browser, store, 6U));
    CHECK(browser.filter().out.empty());
    CHECK(browser.shown().size() == 3U);
    CHECK(!press(browser, store, "X"));
    CHECK(browser.message().substr(0U, 7U) == "no word");
}

TEST_CASE(browse_scrolls_back_and_follows_again) {
    logw::LogStore store{};
    fill(store);
    logw::LogBrowser browser{};
    browser.configure(logw::BrowseSettings{});
    static_cast<void>(frame_options(browser, store, 6U));  // 6 rows for the lines.
    CHECK(!press(browser, store, "\x1b[A"));
    logw::ComposeOptions options{frame_options(browser, store, 6U)};
    CHECK(!browser.following());
    CHECK(options.lines_end == 19U);
    CHECK(options.status.substr(0U, 30U) == "line 19 of 20 (End follows)  \xC2");
    // New lines do not move a scrolled view.
    store.add(logw::Level::kInfo, 0, "line 20");
    options = frame_options(browser, store, 6U);
    CHECK(options.lines_end == 19U);
    CHECK(!press(browser, store, "\x1b[5~"));  // A page (5 rows less one) up.
    options = frame_options(browser, store, 6U);
    CHECK(options.lines_end == 15U);
    CHECK(!press(browser, store, "\x1b[H"));
    options = frame_options(browser, store, 6U);
    CHECK(options.lines_end == 5U);  // The oldest lines fill the rows.
    CHECK(!press(browser, store, "\x1b[A"));
    options = frame_options(browser, store, 6U);
    CHECK(options.lines_end == 5U);
    CHECK(!press(browser, store, "\x1b[F"));
    options = frame_options(browser, store, 6U);
    CHECK(browser.following());
    CHECK(options.lines_end == 21U);
    // Scrolling down to the bottom follows again.
    CHECK(!press(browser, store, "\x1b[A\x1b[B"));
    CHECK(browser.following());
}

TEST_CASE(browse_quits_with_q_or_ctrl_c) {
    logw::LogStore store{};
    fill(store);
    logw::LogBrowser browser{};
    browser.configure(logw::BrowseSettings{});
    CHECK(press(browser, store, "q"));
    CHECK(press(browser, store, "Q"));
    CHECK(!press(browser, store, "/q"));
    CHECK(press(browser, store, "\x03"));  // Also in a prompt.
}

TEST_CASE(browse_prompt_text_is_bounded) {
    logw::LogStore store{};
    fill(store);
    logw::LogBrowser browser{};
    browser.configure(logw::BrowseSettings{});
    CHECK(!press(browser, store, "/" + std::string(300U, 'a')));
    CHECK(browser.prompt_text().size() == logw::kMaxFilterTextBytes);
    CHECK(!press(browser, store,
                 "\x15\xC3\xA9\x7f"
                 "b"));  // Ctrl+U, é, Backspace removes the whole é.
    CHECK(browser.prompt_text() == "b");
}

TEST_CASE(browse_exports_the_lines_shown) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("shown.txt")};
    logw::LogStore store{};
    fill(store);
    logw::LogBrowser browser{};
    browser.configure(logw::BrowseSettings{});
    CHECK(!press(browser, store, "/disk\rf"));
    static_cast<void>(frame_options(browser, store, 6U));
    CHECK(!press(browser, store, "e"));
    CHECK(browser.prompt_text() == logw::kDefaultExportPath);
    CHECK(!press(browser, store, "\x15" + path + "\r"));
    CHECK(browser.message() == "exported 4 lines to " + path);
    const std::string text{file_text(path)};
    CHECK(line_count(text) == 4U);
    CHECK(text.find("line 15 disk\n") != std::string::npos);
    // Again, to the same file: Enter once asks, Enter again replaces it.
    CHECK(!press(browser, store, "0f"));  // Every line.
    static_cast<void>(frame_options(browser, store, 6U));
    CHECK(!press(browser, store, "e"));
    CHECK(browser.prompt_text() == path);  // The last file.
    CHECK(!press(browser, store, "\r"));
    CHECK(browser.prompt() == logw::PromptKind::kExport);
    CHECK(browser.message() == path + " exists: Enter replaces it, Esc keeps it");
    CHECK(line_count(file_text(path)) == 4U);
    CHECK(!press(browser, store, "\r"));
    CHECK(browser.prompt() == logw::PromptKind::kNone);
    CHECK(line_count(file_text(path)) == 20U);
    // A missing folder: the error is the message.
    CHECK(!press(browser, store, "e\x15" + directory.entry("missing/x.csv") + "\r"));
    CHECK(browser.message().substr(0U, 15U) == "export failed (");
}

TEST_CASE(browse_settings_and_the_export_at_exit) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::LogStore store{};
    fill(store);
    logw::BrowseSettings settings{};
    settings.search = "disk";
    settings.filter = true;
    settings.out.push_back(logw::FilterOut{"line 1", logw::FilterField::kAnywhere, 0U, false});  // 1, 10-19.
    settings.levels[logw::level_index(logw::Level::kTrace)] = false;                             // 0, 4, 8, …
    settings.export_path = directory.entry("exit.csv");
    logw::LogBrowser browser{};
    browser.configure(settings);
    const logw::ComposeOptions options{frame_options(browser, store, 6U)};
    CHECK(browser.shown().size() == 1U);  // Only "line 5 disk" (0 is TRACE; 10 and 15 have "line 1").
    CHECK(options.mark == "disk");
    CHECK(browser.export_at_exit(store, 0) == takt::Status::kOk);
    CHECK(browser.exported_at_exit());
    CHECK(browser.exit_export_lines() == 1U);
    const std::string text{file_text(settings.export_path)};
    CHECK(text.find("time,level,message\r\n") != std::string::npos);
    CHECK(text.find("\"line 5 disk\"") != std::string::npos);
    // Without an export path nothing is written.
    logw::LogBrowser other{};
    other.configure(logw::BrowseSettings{});
    CHECK(other.export_at_exit(store, 0) == takt::Status::kOk);
    CHECK(!other.exported_at_exit());
}
