/// @file line_format.hpp
/// @brief Reading another program's log lines (`logwerk tail`): a level and a message from each line,
///        by the patterns of a format file when one is given, and by guessing otherwise.
///
/// A **format file** is UTF-8 text, for example:
/// @code
///   # logwerk-format.conf
///   format = {time} [{level}] {message}
///   format = {level}: {skip} - {message}
///   format = {time} [{object} {level}] {message}
///   level.WARN  = W, WRN
///   level.ERROR = E, ERR, FAIL
/// @endcode
///
/// **Syntax** (parse_line_format()). The text is split into lines at '\n'; a '\r' just before a '\n' (or at the
/// end of the text) is removed. Line numbers count from 1. For each line:
/// 1. Leading and trailing spaces and tabs are removed. An empty line, or one that then starts with '#', is
///    ignored.
/// 2. Otherwise the line must contain '='. The **key** is the text before the first '=', the **value** the text
///    after it, both with leading and trailing spaces and tabs removed. A line without '=', or with an empty
///    key or an empty value, is an error.
/// 3. Key `format` (exactly, lower case): the value is a **pattern** (below). At most kMaxFormatPatterns
///    patterns; their order in the file is the order they are tried.
/// 4. Key `level.<NAME>`: NAME is any word the levels in use know (LevelSet::find(), level_set.hpp: a level's
///    name or one of its words, any ASCII case: `level.warn`, `level.WARNING`, `level.notice`). The value is a list of
///    **level words** separated by ',', each with leading and trailing spaces and tabs removed. Every word must be
///    non-empty, at most kMaxLevelWordBytes bytes, and without spaces or tabs inside. Several lines for the same level
///    add to its words, at most kMaxLevelWords per level. A word given twice, for the same level or for two levels,
///    compared without regard to ASCII case, is an error.
/// 5. Any other key is an error.
/// 6. At the end, a file with no `format` line is an error (error_line 0).
///
/// **Patterns.** A pattern is at most kMaxPatternBytes bytes and is made of literal text and fields:
/// | Field       | Matches                           | Use                                                    |
/// |-------------|-----------------------------------|--------------------------------------------------------|
/// | `{time}`    | one or more bytes                 | skipped (the time shown is when the line was read)     |
/// | `{level}`   | one or more bytes                 | the level word (exactly one `{level}` per pattern)     |
/// | `{message}` | zero or more bytes                | the message (at most one; without it, the whole line)  |
/// | `{skip}`    | zero or more bytes                | ignored                                                |
/// | `{<name>}`  | zero or more bytes                | a **column** named <name> (log/columns.hpp)            |
/// A column's name is 1 … kMaxColumnNameBytes bytes of ASCII letters, digits, '_', '-' and '.', and is shown as
/// written (`{ObjectType}`); names are compared exactly. The four names above are the fields, not columns, in lower
/// case exactly; the same names in another case (`{Level}`, `{TIME}`) are an error, as a likely mistake. A column
/// appears at most once in a pattern. The columns of the file are its distinct names in the order they first appear
/// (patterns in file order, left to right), at most kMaxColumns (more: kResourceLimit); several patterns may share a
/// name, and a pattern may lack some of them.
/// `{{` is a literal '{' and `}}` a literal '}'. Any other '{' or '}' (a name with other characters, such as
/// `{a b}` or `{}`, a '{' without its '}') is an error. Two fields with no literal text between them
/// (`{time}{level}`) are an error, because where one ends would be ambiguous.
///
/// **Matching** (read_line()). The patterns are tried in order; the first that matches decides. A pattern
/// matches a line when, going from left to right:
/// - each literal equals the line's bytes at the current position (exactly: case and spaces count);
/// - a field followed by a literal L takes the bytes up to the **first** occurrence of L at or after the current
///   position (L is not found: no match); then L is matched there;
/// - a field at the end of the pattern takes the rest of the line; a literal at the end must end exactly at the
///   end of the line;
/// - `{time}` and `{level}` must take at least one byte.
/// The text taken by `{level}`, by `{message}` and by a column then has leading and trailing spaces and tabs removed,
/// so that aligned columns (`INFO  message`, `[ WARN]`) match. The level word must then be one of the file's level
/// words (compared without regard to ASCII case) or, failing that, a word the levels know (LevelSet::find()); if
/// it is neither, the pattern does not match and the next one is tried.
/// A line that no pattern matches — and every line when there is no format — is **guessed**: its level is the
/// one LevelSet::detect() finds, else the levels' default_level(), and its message is the whole line. (With
/// builtin_levels(), the default, that is detect_level(line, Level::kInfo).)
///
/// Every loop is bounded by the sizes of the line and of the patterns (no regular expressions, no
/// backtracking). Consumer side: LineFormat holds std::string and std::vector, sized by the limits above.

#ifndef LOGW_LOG_LINE_FORMAT_HPP
#define LOGW_LOG_LINE_FORMAT_HPP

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

/// Limits of a format file.
inline constexpr std::size_t kMaxFormatFileBytes{65536U};
inline constexpr std::size_t kMaxFormatPatterns{16U};
inline constexpr std::size_t kMaxPatternBytes{256U};
inline constexpr std::size_t kMaxLevelWords{32U};
inline constexpr std::size_t kMaxLevelWordBytes{16U};

/// The format file `logwerk tail` uses when it finds one in the working directory and none is named.
inline constexpr std::string_view kDefaultFormatFile{"logwerk-format.conf"};

/// A part of a pattern.
enum class PatternPart : std::uint8_t {
    kLiteral,  ///< Text to match exactly (Pattern::literals holds it).
    kTime,
    kLevel,
    kMessage,
    kSkip,
    kColumn,  ///< A named field: Pattern::columns holds its column number.
};

/// One parsed `format` line. parts[i] == kLiteral uses literals[i] (with `{{` and `}}` already turned into
/// '{' and '}'); for a field, literals[i] is empty. Adjacent literal text is one part. columns[i] is the column
/// number (an index into LineFormat::column_names) when parts[i] == kColumn, 0 otherwise.
struct Pattern final {
    std::vector<PatternPart> parts;
    std::vector<std::string> literals;
    std::vector<std::uint8_t> columns;
};

/// A parsed format file. An empty LineFormat (the default) has no patterns: read_line() then guesses every line.
struct LineFormat final {
    std::vector<Pattern> patterns;
    /// The file's level words for each level, indexed by level_index(), in the order of the file.
    std::array<std::vector<std::string>, kMaxLevels> level_words{};
    /// The columns' names, at most kMaxColumns, in the order they first appear in the file.
    std::vector<std::string> column_names;
    /// The levels in use: those parse_line_format() was given. Set it on a LineFormat without patterns (no format
    /// file) so that the guess knows the user's levels.
    LevelSet levels{builtin_levels()};
};

/// Parses the text of a format file (syntax above).
/// @param error_line set to the 1-based number of the line with the error, or 0 (no error, or an error not tied
///        to one line: the size of the text, no `format` line).
/// @return kOk and @p format replaced; kResourceLimit for text.size() > kMaxFormatFileBytes (error_line 0), a
///         pattern longer than kMaxPatternBytes, more than kMaxFormatPatterns patterns, more than kMaxLevelWords
///         words for one level or more than kMaxColumns columns (error_line: that line); kInvalidArgument for any other
///         error of the syntax. On error @p format is left untouched.
/// @param levels the levels in use, which `level.<NAME>` keys name; kept in format.levels.
[[nodiscard]] takt::Status parse_line_format(std::string_view text, LineFormat& format, std::size_t& error_line,
                                             const LevelSet& levels = builtin_levels()) noexcept;

/// Reads the file @p path (takt::read_text_file() into a buffer of kMaxFormatFileBytes + 1 bytes) and parses
/// it with parse_line_format().
/// @return kOk; kResourceLimit for a file larger than kMaxFormatFileBytes (read_text_file()'s kOutOfRange, with
///         error_line 0); the file errors of read_text_file() (kNotFound, kPermissionDenied, kInvalidArgument for
///         a NUL in the file, …, with error_line 0); parse_line_format()'s errors. On error @p format is left
///         untouched.
[[nodiscard]] takt::Status load_line_format(const char* path, LineFormat& format, std::size_t& error_line,
                                            const LevelSet& levels = builtin_levels()) noexcept;

/// What read_line() found in a line.
struct ReadLine final {
    Level level{Level::kInfo};
    std::string_view message;  ///< A part of the line given to read_line() (valid as long as it is).
    bool matched{false};       ///< true if a pattern matched; false if the line was guessed.
    /// Index i: what column i took (trimmed; parts of the line); empty for a column the pattern lacks, and for
    /// every column of a guessed line.
    ColumnViews columns{};
};

/// The level and message of @p line (without its line ending: the caller strips '\n' and "\r\n") by @p format's
/// patterns, or by the guess when none matches (rules above).
/// The levels are format.levels; the level found may be one not in use (a removed built-in level): the store
/// routes it (log/store.hpp).
[[nodiscard]] ReadLine read_line(const LineFormat& format, std::string_view line) noexcept;

}  // namespace logw

#endif  // LOGW_LOG_LINE_FORMAT_HPP
