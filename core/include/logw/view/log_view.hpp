/// @file log_view.hpp
/// @brief What the GUI's logs pane shows of a LogStore: the lines that pass a filter (levels on or off, a text to
///        search for, words that hide the lines containing them), kept up to date as lines arrive without examining
///        the whole history every frame.
///
/// @code
///   logw::LogFilter filter{};               // every level, no text
///   filter.levels[logw::level_index(logw::Level::kTrace)] = false;
///   filter.text = "timeout";
///   filter.out.push_back(logw::FilterOut{"heartbeat"});   // hides the lines containing it
///   logw::FilteredLines shown{};
///   shown.update(store, filter);              // every frame: only the new lines are examined
///   for (std::size_t i{0U}; i < shown.size(); ++i) {
///       const logw::StoredLine& line{store.line(shown.store_index(i, store))};
///   }
/// @endcode
/// Consumer side (the GUI's thread): FilteredLines holds at most store.size() numbers.

#ifndef LOGW_VIEW_LOG_VIEW_HPP
#define LOGW_VIEW_LOG_VIEW_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/store.hpp"

namespace logw {

/// Longest search text used, in bytes; a longer LogFilter::text is used cut to utf8_prefix_bytes(text, this).
inline constexpr std::size_t kMaxFilterTextBytes{256U};

/// Most words a filter hides lines by (LogFilter::out); those after them are not used.
inline constexpr std::size_t kMaxFilterOuts{64U};

/// Where a FilterOut word is looked for.
enum class FilterField : std::uint8_t {
    kAnywhere,  ///< The message and every column.
    kMessage,   ///< The message only.
    kColumn,    ///< One column only (FilterOut::column).
};

/// A word that hides the lines that contain it (the GUI's "Filter out").
struct FilterOut final {
    /// Used as LogFilter::text is: its first utf8_prefix_bytes(text, kMaxFilterTextBytes) bytes; empty hides nothing.
    std::string text;
    FilterField field{FilterField::kAnywhere};
    /// kColumn: the column's index (LogStore::column_names()); a line without that column is not hidden by it.
    std::size_t column{0U};
    /// As LogFilter::match_case, for this word.
    bool match_case{false};
};

struct LogFilter final {
    /// Indexed by level_index(): whether lines of that level are shown (every id, built-in or not, at first).
    std::array<bool, kMaxLevels> levels{
        {true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true}};
    /// Shown lines contain it; empty shows every line of the shown levels.
    std::string text;
    /// false: ASCII letters match without regard to case (other bytes exactly); true: every byte exactly.
    bool match_case{false};
    /// Lines that contain any of these, where each says, are not shown (the first kMaxFilterOuts of them).
    std::vector<FilterOut> out;
};

/// The part of @p filter's text that is used: its first utf8_prefix_bytes(text, kMaxFilterTextBytes) bytes
/// (text/width.hpp).
[[nodiscard]] std::string_view used_text(const LogFilter& filter) noexcept;

/// Whether two filters show the same lines: the same levels, the same match_case, the same used_text(), and the
/// same words to filter out (the first kMaxFilterOuts of each, in order: the same used text, field, column and
/// match_case).
[[nodiscard]] bool same_filter(const LogFilter& a, const LogFilter& b) noexcept;

/// Whether @p out hides @p line: its used text is not empty and occurs (a substring, compared as its match_case says)
/// in line.text or one of its column values (kAnywhere), in line.text (kMessage), or in the value of column
/// out.column when the line has it (kColumn). Bounded by the sizes.
[[nodiscard]] bool filter_out_matches(const FilterOut& out, const StoredLine& line) noexcept;

/// Whether @p line passes @p filter: its level is on, none of the first kMaxFilterOuts of filter.out hides it
/// (filter_out_matches()), and used_text(filter) is empty or occurs in line.text or in one of its column values (a
/// substring, compared as described at LogFilter::match_case). Bounded by the sizes.
[[nodiscard]] bool filter_matches(const LogFilter& filter, const StoredLine& line) noexcept;

/// Where @p needle first occurs in @p haystack at or after byte @p from, comparing ASCII letters without regard to
/// case unless @p match_case (as LogFilter::match_case). Bounded by the sizes.
/// @return the byte offset; std::string_view::npos when it does not occur, when @p needle is empty or when @p from
///         is past the end.
[[nodiscard]] std::size_t find_text(std::string_view haystack, std::string_view needle, bool match_case,
                                    std::size_t from = 0U) noexcept;

/// The lines of a LogStore that pass a filter, oldest first.
///
/// Lines are remembered by their **number**: the line at store index i has the number
/// store.total() - store.size() + i, so a line keeps its number while newer lines arrive and older ones leave.
class FilteredLines final {
public:
    /// Brings the list up to date with @p store and @p filter.
    /// - **Rebuild** — examine every line held, oldest first, and keep the numbers of those that pass — on the
    ///   first update, or when same_filter(filter, the previous update's filter) is false, or store.generation()
    ///   differs from the previous update's, or store.total() is less than the previous update's total, or
    ///   store.total() == UINT64_MAX (numbers no longer grow).
    /// - Otherwise **incremental**: first the numbers below store.total() - store.size() (lines that left the
    ///   store) are removed from the front; then, with n = store.total() - the previous total, the newest
    ///   min(n, store.size()) lines are examined, oldest first, and the numbers of those that pass are appended.
    /// Then the filter (a copy), the generation and the total are remembered for the next update.
    void update(const LogStore& store, const LogFilter& filter) noexcept;

    /// Lines shown.
    [[nodiscard]] std::size_t size() const noexcept;

    /// @pre i < size() and @p store is the store of the last update, unchanged since.
    /// @return the store index (for store.line()) of the i-th shown line: its number - (store.total() -
    ///         store.size()).
    [[nodiscard]] std::size_t store_index(std::size_t i, const LogStore& store) const noexcept;

    /// @pre i < size().
    /// @return the number of the i-th shown line.
    [[nodiscard]] std::uint64_t number(std::size_t i) const noexcept;

    /// The position of the first shown line whose number is @p number or more: size() when there is none. With
    /// number(), it finds a line again after lines arrive or leave (a search's current match). O(log size()).
    [[nodiscard]] std::size_t lower_bound(std::uint64_t number) const noexcept;

    /// How many lines the last update examined with filter_matches() (for the tests: a rebuild examines every
    /// line held, an incremental update only the new ones).
    [[nodiscard]] std::size_t examined() const noexcept;

    /// Forgets everything: the next update rebuilds.
    void reset() noexcept;

private:
    std::deque<std::uint64_t> numbers_;  // The numbers of the shown lines, increasing.
    LogFilter filter_{};
    std::uint64_t generation_{0U};
    std::uint64_t total_{0U};
    std::size_t examined_{0U};
    bool ready_{false};
};

}  // namespace logw

#endif  // LOGW_VIEW_LOG_VIEW_HPP
