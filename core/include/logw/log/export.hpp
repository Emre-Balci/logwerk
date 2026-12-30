/// @file export.hpp
/// @brief Saving log lines to a file: plain text (.txt) or comma-separated values (.csv), with the full date and
///        time of each line. The GUI exports the lines its logs pane shows (FilteredLines, view/log_view.hpp).
///
/// .txt, one line per record, as the logs pane shows it but with the date:
///     2026-11-25 14:03:21.123 WARN  disk almost full
/// .csv (RFC 4180, UTF-8 with a byte order mark so that spreadsheets read it as UTF-8, lines ending in CR LF):
///     time,level,message
///     2026-11-25 14:03:21.123,WARN,"disk almost full"
/// With columns (log/columns.hpp), they come between the level and the message, as in the views:
///     2026-11-25 14:03:21.123 WARN  Motor   disk almost full
///     time,level,"object",message
///     2026-11-25 14:03:21.123,WARN,"Motor","disk almost full"
/// Consumer side (it allocates and writes a file).

#ifndef LOGW_LOG_EXPORT_HPP
#define LOGW_LOG_EXPORT_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level_set.hpp"
#include "logw/log/columns.hpp"
#include "logw/log/store.hpp"
#include "logw/view/log_view.hpp"
#include "takt/core/status.hpp"

namespace logw {

enum class ExportFormat : std::uint8_t {
    kText,  ///< .txt
    kCsv,   ///< .csv
};

/// Characters of format_date_time()'s text: "YYYY-MM-DD HH:MM:SS.mmm".
inline constexpr std::size_t kDateTimeWidth{23U};
using DateTimeText = std::array<char, kDateTimeWidth>;

/// The range format_date_time() shows: 0001-01-01 00:00:00.000 … 9999-12-31 23:59:59.999 UTC, in Unix ms.
inline constexpr std::int64_t kMinDateTimeMs{-62135596800000};
inline constexpr std::int64_t kMaxDateTimeMs{253402300799999};

/// The CSV header line, after the byte order mark.
inline constexpr std::string_view kCsvHeader{"time,level,message\r\n"};
/// UTF-8's byte order mark, at the start of a .csv.
inline constexpr std::string_view kUtf8Bom{"\xEF\xBB\xBF"};

/// How many bytes export_to_file() gathers before each write.
inline constexpr std::size_t kExportChunkBytes{65536U};

/// Formats @p unix_ms shifted by @p utc_offset_minutes as "YYYY-MM-DD HH:MM:SS.mmm" (proleptic Gregorian
/// calendar, 24-hour clock, zero-padded). Computed in std::int64_t: t = unix_ms + utc_offset_minutes × 60 000
/// (saturating at INT64_MIN and INT64_MAX: any unix_ms and offset are safe),
/// then clamped to kMinDateTimeMs … kMaxDateTimeMs; days and the time of day are taken with floor division, so
/// t = -1 is "1969-12-31 23:59:59.999".
/// Examples: (0, 0) → "1970-01-01 00:00:00.000"; (1 732 442 401 234, 0) → "2024-11-24 10:00:01.234";
/// (1 732 442 401 234, 180) → "2024-11-24 13:00:01.234"; (951 782 400 000, 0) → "2000-02-29 00:00:00.000".
/// Real offsets are -1440 … 1440 minutes.
[[nodiscard]] DateTimeText format_date_time(std::int64_t unix_ms, std::int32_t utc_offset_minutes) noexcept;

/// The columns an export writes: a store's column_names() and column_width()s (export_columns()). None by default.
struct ExportColumns final {
    std::vector<std::string> names;
    std::array<std::size_t, kMaxColumns> widths{};
};

/// The columns of @p store, for begin_export() and append_export_line().
[[nodiscard]] ExportColumns export_columns(const LogStore& store) noexcept;

/// Appends what comes before the lines: nothing for kText; for kCsv kUtf8Bom, then the header: kCsvHeader without
/// columns, and otherwise "time,level,", each name of @p columns quoted as a CSV text (below) and followed by ',',
/// then "message\r\n".
void begin_export(ExportFormat format, std::string& out, const ExportColumns& columns = ExportColumns{}) noexcept;

/// Appends one line for @p line (whose text the store has already sanitised: it holds no control characters):
/// - kText: format_date_time(line.unix_ms, offset), ' ', the level's name (@p levels' name(line.level)) padded with
///   spaces to levels.name_width(), ' ', then for each column i of @p columns whose width w is not 0 its value
///   fitted to w cells (fit(), text/width.hpp), padded with spaces to w, and ' ', then line.text, '\n'.
/// - kCsv: format_date_time(…), ',', the level's name (not padded), ',', for each column of @p columns (whatever
///   its width) its quoted value and ',', then the quoted text, "\r\n". A quoted text is '"', then — when the
///   text starts with '=', '+', '-' or '@', which spreadsheets would take for a formula — a single quote '\'',
///   then the text with every '"' doubled, then '"'. An empty text gives "".
/// Other values of @p format append nothing.
void append_export_line(ExportFormat format, const StoredLine& line, std::int32_t utc_offset_minutes, std::string& out,
                        const LevelSet& levels = builtin_levels(),
                        const ExportColumns& columns = ExportColumns{}) noexcept;

/// Writes @p shown's lines of @p store, in order, to the file @p path (created, or truncated): begin_export(),
/// then append_export_line() for each (with store.levels() and export_columns(store)), written with takt::File whenever
/// kExportChunkBytes have gathered and at the end (so memory stays bounded whatever the number of lines), then closed.
/// @pre @p shown was last updated with @p store, which has not changed since.
/// @return kOk; kInvalidArgument for a null path; takt::File's errors (kNotFound for a missing directory,
///         kPermissionDenied, kResourceLimit for a full disk, …), the file then possibly partly written.
[[nodiscard]] takt::Status export_to_file(const char* path, ExportFormat format, const LogStore& store,
                                          const FilteredLines& shown, std::int32_t utc_offset_minutes) noexcept;

}  // namespace logw

#endif  // LOGW_LOG_EXPORT_HPP
