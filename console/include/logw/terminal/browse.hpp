/// @file browse.hpp
/// @brief What logwerk's keys do to its logs: search (marks, the current match, n/N), the search as a filter,
///        levels shown or hidden, words that hide lines (filter out), export of the lines shown, and scrolling back
///        through the history. The view (view.hpp) gives it the keys and draws what compose() says; the commands'
///        options set where it starts (BrowseSettings, command_options.hpp).
///
/// The keys, when no prompt is open:
///
///     /           search: type a text, Enter finds it (the newest match first), Esc leaves it as it was
///     n  N        the match before (older, up) / after (newer, down), round at the ends
///     f           show only the lines that have the search (the filter), or every line again
///     c           match case on or off (the search, and the words filter out adds after it)
///     x           filter out: type a word, Tab chooses where (anywhere, the message, a column), Enter hides the
///                 lines that have it
///     X           show the lines the last word hid again
///     1 … 9       hide or show the levels, in the levels' order; 0 shows every level
///     e           export the lines shown to a file (.csv: CSV, else text)
///     Up Down PgUp PgDn Home    scroll back through the history; End (or scrolling to the bottom) follows again
///     Esc         clear the search;  ? or h  these keys;  q or Ctrl+C  quit
///
/// In a prompt: the text is typed at its end, Backspace removes a character, Ctrl+U all of it, Enter takes it,
/// Esc closes it. Consumer side (the view's thread): it allocates within the limits below.

#ifndef LOGW_TERMINAL_BROWSE_HPP
#define LOGW_TERMINAL_BROWSE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/store.hpp"
#include "logw/terminal/keys.hpp"
#include "logw/view/frame.hpp"
#include "logw/view/log_view.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// Longest file name typed in the export prompt, in bytes.
inline constexpr std::size_t kMaxExportPathBytes{1024U};

/// The export prompt's first text when no file was named before.
inline constexpr std::string_view kDefaultExportPath{"logwerk-export.txt"};

/// Every level shown (indexed by level_index()), as LogFilter::levels starts.
inline constexpr std::array<bool, kMaxLevels> kAllLevelsShown{
    {true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true}};

/// Where a LogBrowser starts (the commands' options, command_options.hpp: read_browse_options()).
struct BrowseSettings final {
    /// --search: the text searched for (its first kMaxFilterTextBytes bytes are used, as LogFilter::text).
    std::string search{};
    /// --match-case.
    bool match_case{false};
    /// --filter: only the lines that have the search are shown.
    bool filter{false};
    /// --filter-out (each anywhere, without regard to case); the first kMaxFilterOuts are used.
    std::vector<FilterOut> out{};
    /// --hide-levels: indexed by level_index(), false for a level hidden.
    std::array<bool, kMaxLevels> levels{kAllLevelsShown};
    /// --export: the lines shown are written there when the view ends (LogBrowser::export_at_exit()); empty for
    /// none. Also the export prompt's first text.
    std::string export_path{};
};

/// What a prompt is for.
enum class PromptKind : std::uint8_t {
    kNone,
    kSearch,
    kFilterOut,
    kExport,
};

class LogBrowser final {
public:
    /// Starts again from @p settings: no prompt, following the newest lines.
    void configure(const BrowseSettings& settings) noexcept;

    /// Acts on one key (see the file's comment), with @p store as it was at the last update() (the lines of a
    /// scroll and an export). Sets @p quit for q or Q with no prompt open, and for Ctrl+C.
    /// @param utc_offset_minutes for the times of an export.
    void handle_key(const Key& key, const LogStore& store, std::int32_t utc_offset_minutes, bool& quit) noexcept;

    /// Brings the shown lines and the search's matches up to date with @p store (only the new lines are examined
    /// when nothing else changed: FilteredLines::update()); a new search makes its newest match current, and that
    /// match, or the one n or N went to, is scrolled to the middle of the logs.
    void update(const LogStore& store) noexcept;

    /// Sets @p options' lines, lines_end, mark, mark_case, has_current, current and status (frame.hpp) for logs of
    /// @p log_rows rows (Layout::logs.rows), from the state of the last update(). The status row is shown while a
    /// prompt is open, after a key that has something to say (an export's result, the keys' help), and while the
    /// search, a hidden level or a word filtering out is in use or the logs are scrolled back; then the lines have
    /// one row less. The status' text stays valid until the next call of a member function that is not const.
    void compose(const LogStore& store, std::uint32_t log_rows, ComposeOptions& options) noexcept;

    /// Writes the lines shown, in order, to @p path: CSV when its extension is .csv (any case), else text
    /// (export_to_file(), log/export.hpp; autosave_format()). @p lines is set to how many were written.
    /// @pre update() was last called with @p store, unchanged since.
    /// @return export_to_file()'s status.
    [[nodiscard]] takt::Status export_shown(const LogStore& store, const char* path, std::int32_t utc_offset_minutes,
                                            std::size_t& lines) const noexcept;

    /// When the settings had an export_path: update(), then export_shown() to it; its status and the number of lines
    /// are kept for exit_export(). Otherwise kOk and nothing is written.
    takt::Status export_at_exit(const LogStore& store, std::int32_t utc_offset_minutes) noexcept;

    /// What export_at_exit() did: whether it wrote (or tried), its status and its lines.
    [[nodiscard]] bool exported_at_exit() const noexcept {
        return exit_exported_;
    }
    [[nodiscard]] takt::Status exit_export_status() const noexcept {
        return exit_status_;
    }
    [[nodiscard]] std::size_t exit_export_lines() const noexcept {
        return exit_lines_;
    }

    /// The lines shown, as of the last update().
    [[nodiscard]] const FilteredLines& shown() const noexcept {
        return shown_;
    }
    /// The filter they pass: the levels, the words filtering out, and the search's text when the filter is on.
    [[nodiscard]] const LogFilter& filter() const noexcept {
        return filter_;
    }
    /// The search's text (as typed), and the number of the current match while has_match().
    [[nodiscard]] std::string_view search() const noexcept {
        return search_;
    }
    [[nodiscard]] bool has_match() const noexcept {
        return has_match_;
    }
    [[nodiscard]] std::uint64_t current_match() const noexcept {
        return current_match_;
    }
    /// The matches among the lines of the shown levels, as of the last update().
    [[nodiscard]] const FilteredLines& matches() const noexcept {
        return matched_;
    }
    [[nodiscard]] bool following() const noexcept {
        return follow_;
    }
    [[nodiscard]] PromptKind prompt() const noexcept {
        return prompt_;
    }
    /// The text typed in the open prompt.
    [[nodiscard]] std::string_view prompt_text() const noexcept {
        return input_;
    }
    /// The last key's message (an export's result, a refusal, the keys' help); empty for none.
    [[nodiscard]] std::string_view message() const noexcept {
        return message_;
    }
    /// The status text of the last compose(); empty when the status row was not shown.
    [[nodiscard]] std::string_view status() const noexcept {
        return status_;
    }

private:
    void handle_command(std::string_view text, const LogStore& store, bool& quit) noexcept;
    void handle_move(KeyCode code) noexcept;
    void toggle_level(char digit, const LogStore& store) noexcept;
    void toggle_filter() noexcept;
    void remove_word() noexcept;
    void handle_prompt_key(const Key& key, const LogStore& store, std::int32_t utc_offset_minutes) noexcept;
    void take_prompt(const LogStore& store, std::int32_t utc_offset_minutes) noexcept;
    void take_export(const LogStore& store, std::int32_t utc_offset_minutes) noexcept;
    void open_prompt(PromptKind kind, std::string_view text) noexcept;
    void move_match(bool newer) noexcept;
    void scroll(std::int64_t rows) noexcept;
    void set_end(std::size_t end, bool follow_at_bottom) noexcept;
    [[nodiscard]] std::size_t end_position() const noexcept;
    [[nodiscard]] std::size_t lowest_end() const noexcept;
    [[nodiscard]] bool wants_status(const LogStore& store) const noexcept;
    void make_status(const LogStore& store) noexcept;
    [[nodiscard]] std::string prompt_status(const LogStore& store) const noexcept;
    void append_state(const LogStore& store, std::string& text) const noexcept;

    LogFilter filter_{};  // Levels and words; the text is the search's when filter_on_.
    LogFilter match_filter_{};
    FilteredLines shown_{};
    FilteredLines matched_{};
    std::string search_{};
    std::string searched_{};  // The search's used text at the last update().
    bool searched_case_{false};
    bool match_case_{false};
    bool filter_on_{false};
    bool has_match_{false};
    std::uint64_t current_match_{0U};
    bool scroll_to_match_{false};
    bool follow_{true};
    std::uint64_t anchor_{0U};     // While !follow_: the number of the line on the logs' last row.
    std::uint32_t page_rows_{1U};  // The lines' rows at the last compose().
    PromptKind prompt_{PromptKind::kNone};
    std::string input_{};
    std::size_t out_place_{0U};  // Where the filter out prompt's word looks: 0 anywhere, 1 the message, 2 + c column c.
    std::string confirm_path_{};  // An existing file Enter was pressed for once: the next Enter replaces it.
    std::string export_path_{};
    std::string exit_path_{};
    bool exit_exported_{false};
    takt::Status exit_status_{takt::Status::kOk};
    std::size_t exit_lines_{0U};
    std::string message_{};
    std::string status_{};
    bool new_search_{true};  // The search was given or taken again: its newest match becomes current.
};

}  // namespace logw

#endif  // LOGW_TERMINAL_BROWSE_HPP
