/// @file store.hpp
/// @brief What the views show: for each level its count and latest record, and the recent lines.
///
/// One thread owns a LogStore (the view's thread): it adds the drained entries and lines, and the frame is
/// drawn from it. No locks; no other thread may touch it.

#ifndef LOGW_LOG_STORE_HPP
#define LOGW_LOG_STORE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/level/level_set.hpp"
#include "logw/log/columns.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// Limits of StoreConfig.
inline constexpr std::size_t kMaxHistoryLines{1000000U};
inline constexpr std::size_t kMinMessageBytes{16U};
inline constexpr std::size_t kMaxMessageBytes{65536U};

struct StoreConfig final {
    /// How many recent lines are kept (the oldest is dropped first). 1 … kMaxHistoryLines.
    std::size_t history_lines{10000U};
    /// Longest stored message in bytes, after sanitising. kMinMessageBytes … kMaxMessageBytes.
    std::size_t max_message_bytes{1024U};
};

/// One stored line: sanitised text (text/sanitize.hpp), cut to max_message_bytes, and its columns' values
/// (log/columns.hpp), each sanitised and cut to kMaxColumnValueBytes.
struct StoredLine final {
    Level level{Level::kInfo};
    std::int64_t unix_ms{0};
    std::string text;
    ColumnValues columns{};
    /// Where it came from, in a store that merges others (copy_new_lines()): the id the caller gave its source; 0 in
    /// a store of one source.
    std::uint32_t source{0U};
};

/// Per level: how many records arrived, and the latest one.
struct LevelSummary final {
    std::uint64_t count{0U};
    bool has_latest{false};
    std::int64_t latest_unix_ms{0};
    std::string latest_text;  ///< Sanitised and cut like StoredLine::text.
};

class LogStore final {
public:
    LogStore() noexcept = default;

    /// Validates @p config and empties the store (lines, summaries, total, dropped); version() advances.
    /// @return kOk; kInvalidArgument if a field is outside its limits (the store is then left as it was).
    [[nodiscard]] takt::Status init(const StoreConfig& config) noexcept;

    /// Adds one record. Before a successful init() it does nothing. The level is first routed by levels()
    /// (LevelSet::route(), level_set.hpp): a record of a level not in use is dropped (nothing changes, not even
    /// total()) or given the default level.
    ///
    /// The text is sanitize(message) (text/sanitize.hpp), cut to its first
    /// utf8_prefix_bytes(sanitised, max_message_bytes) bytes (text/width.hpp), made by the bounded sanitize() so
    /// that a long message is never copied whole. Then:
    /// - the level's count increases by one (saturating at UINT64_MAX), and its latest becomes this record
    ///   (has_latest = true, latest_unix_ms = unix_ms, latest_text = the text) — whatever unix_ms is, the latest
    ///   is the last one added, not the one with the greatest time;
    /// - the line is appended to the history; when history_lines are already held, the oldest is removed first;
    /// - total() increases by one (saturating), and version() advances.
    /// Each of @p columns is sanitised and cut to its first utf8_prefix_bytes(value, kMaxColumnValueBytes) bytes;
    /// the line holds the values up to the last non-empty one (StoredLine::columns.count), and column_width()
    /// of each grows to the value's display_width() (text/width.hpp) when it is wider, up to kMaxColumnCells.
    /// The line keeps @p source (StoredLine::source).
    void add(Level level, std::int64_t unix_ms, std::string_view message, const ColumnViews& columns = ColumnViews{},
             std::uint32_t source = 0U) noexcept;

    /// Names the columns the views show (LineFormat::column_names, log/line_format.hpp): the first kMaxColumns
    /// of @p names, each sanitised and cut to kMaxColumnNameBytes. The lines held keep their values. The widths
    /// start again from 0, and version() advances. Allowed before init(); none at first.
    void set_columns(const std::vector<std::string>& names) noexcept;

    /// The columns' names, as set_columns() kept them: the views show column i for i < column_names().size().
    [[nodiscard]] const std::vector<std::string>& column_names() const noexcept;

    /// The widest value of column @p index added since init(), clear() or set_columns(), in terminal cells, at
    /// most kMaxColumnCells; 0 for a column without any value yet (the views then leave it out), and for
    /// index >= kMaxColumns.
    [[nodiscard]] std::size_t column_width(std::size_t index) const noexcept;

    /// Uses @p levels from now on (the default is builtin_levels()). The lines held are routed again, oldest
    /// first: a line of a level no longer in use is removed from the history or given the default level, by
    /// @p levels' removed(). The summaries of the levels no longer in use are emptied (the others keep their
    /// counts: records are not counted again). total() becomes size(), and generation() and version() advance
    /// (line numbers start again). Allowed before init().
    void set_levels(const LevelSet& levels) noexcept;

    /// The levels in use: names, order, looks (for the views).
    [[nodiscard]] const LevelSet& levels() const noexcept;

    /// Sets the count of records lost before reaching the store (the sum of the sources' dropped counts);
    /// version() advances only when the value changes.
    void set_dropped(std::uint64_t dropped) noexcept;

    /// Empties the lines and the summaries and sets total() to 0, keeping the configuration and dropped();
    /// version() advances.
    void clear() noexcept;

    [[nodiscard]] const LevelSummary& summary(Level level) const noexcept;

    /// Number of lines held: min(lines added since init() or clear(), history_lines).
    [[nodiscard]] std::size_t size() const noexcept;

    /// @pre index < size(). Index 0 is the oldest line held, size() - 1 the newest.
    [[nodiscard]] const StoredLine& line(std::size_t index) const noexcept;

    /// Records added since init() or clear() (saturating).
    [[nodiscard]] std::uint64_t total() const noexcept;

    [[nodiscard]] std::uint64_t dropped() const noexcept;

    /// 0 after construction; advances by one on every change (init(), add(), clear(), a changed set_dropped()).
    /// The view redraws when it differs from the value it drew.
    [[nodiscard]] std::uint64_t version() const noexcept;

    /// 0 after construction; advances by one on every successful init() and every clear() — the changes after
    /// which line numbers start again (total() back to 0). Readers that remember lines by their number
    /// (FilteredLines, view/log_view.hpp) start over when it changes.
    [[nodiscard]] std::uint64_t generation() const noexcept;

    [[nodiscard]] const StoreConfig& config() const noexcept;

private:
    StoreConfig config_{};
    bool ready_{false};
    std::vector<StoredLine> ring_;  // Grows to history_lines, then is reused as a ring.
    std::size_t head_{0U};          // Index in ring_ of the oldest line once the ring is full.
    std::array<LevelSummary, kMaxLevels> summaries_{};
    std::vector<std::string> column_names_;
    std::array<std::size_t, kMaxColumns> column_widths_{};
    LevelSet levels_{builtin_levels()};
    std::uint64_t total_{0U};
    std::uint64_t dropped_{0U};
    std::uint64_t version_{0U};
    std::uint64_t generation_{0U};
};

/// Adds to @p to the lines added to @p from since it had @p total_before lines in all (LogStore::total()) and the
/// generation @p generation_before: the newest min(from.total() - total_before, from.size()) lines of @p from, oldest
/// first, each with its level, time, text and columns (LogStore::add(), which routes them by @p to's levels). None
/// when from.generation() changed (cleared, or init() again) or @p total_before is above from.total(). For a view
/// that merges several stores (logwerk-gui's "All"): lines already gone from @p from's history are not seen, so add
/// no more lines to @p from between two calls than it holds (history_lines).
/// Each copy has @p source as its StoredLine::source, so that the merged view can tell where it came from.
/// @return the lines given to @p to.
std::size_t copy_new_lines(const LogStore& from, std::uint64_t total_before, std::uint64_t generation_before,
                           LogStore& to, std::uint32_t source = 0U) noexcept;

}  // namespace logw

#endif  // LOGW_LOG_STORE_HPP
