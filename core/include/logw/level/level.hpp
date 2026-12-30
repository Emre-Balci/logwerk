/// @file level.hpp
/// @brief The six log levels, their names, and finding a level in text.
///
/// The enumeration and its names are complete here (constexpr). parse_level() and detect_level() read levels
/// written by people or by other programs (command-line options, lines of a followed file); they are
/// implemented in src/level/level.cpp.

#ifndef LOGW_LEVEL_LEVEL_HPP
#define LOGW_LEVEL_LEVEL_HPP

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "takt/core/status.hpp"
#include "takt/diagnostics/logger.hpp"

namespace logw {

/// A record's level. The six named values are the built-in levels, in increasing severity, ids 0 to 5
/// (level_index()). Ids 6 to kMaxLevels - 1 are the user's own levels (custom_level(), level_set.hpp), which a
/// levels file names and orders; the built-in ones can be removed there.
enum class Level : std::uint8_t {
    kTrace,
    kDebug,
    kInfo,
    kWarn,
    kError,
    kFatal,
};

/// Number of built-in levels.
inline constexpr std::size_t kLevelCount{6U};

/// Number of level ids, built-in and the user's own; arrays indexed by level_index() have this size.
inline constexpr std::size_t kMaxLevels{16U};

/// Number of ids for the user's own levels.
inline constexpr std::size_t kMaxCustomLevels{kMaxLevels - kLevelCount};

/// Longest level name (to_string()), in characters: "TRACE", "DEBUG", "ERROR" and "FATAL".
inline constexpr std::size_t kLevelNameWidth{5U};

/// @return the level's id, 0 (kTrace) to 5 (kFatal) for the built-in levels, up to kMaxLevels - 1.
[[nodiscard]] constexpr std::size_t level_index(const Level level) noexcept {
    return static_cast<std::size_t>(level);
}

/// @pre index < kMaxLevels. An index out of range gives kFatal.
[[nodiscard]] constexpr Level level_from_index(const std::size_t index) noexcept {
    // Deviation (MISRA C++:2023 Rule 10.2.3): a Level is an id below kMaxLevels; the names are the built-in ones.
    return (index < kMaxLevels) ? static_cast<Level>(index) : Level::kFatal;
}

/// Whether @p level is one of the six built-in levels.
[[nodiscard]] constexpr bool is_builtin(const Level level) noexcept {
    return level_index(level) < kLevelCount;
}

/// The id of the user's level number @p n (0 = the first new level of a levels file). @pre n < kMaxCustomLevels;
/// out of range gives kFatal.
[[nodiscard]] constexpr Level custom_level(const std::size_t n) noexcept {
    return (n < kMaxCustomLevels) ? level_from_index(kLevelCount + n) : Level::kFatal;
}

/// @return "TRACE", "DEBUG", "INFO", "WARN", "ERROR" or "FATAL" (upper case, at most kLevelNameWidth
///         characters), or "?" for any other id (the user's levels are named by a LevelSet, level_set.hpp).
[[nodiscard]] constexpr std::string_view to_string(const Level level) noexcept {
    std::string_view text{"?"};
    switch (level) {
        case Level::kTrace:
            text = "TRACE";
            break;
        case Level::kDebug:
            text = "DEBUG";
            break;
        case Level::kInfo:
            text = "INFO";
            break;
        case Level::kWarn:
            text = "WARN";
            break;
        case Level::kError:
            text = "ERROR";
            break;
        case Level::kFatal:
            text = "FATAL";
            break;
    }
    return text;
}

/// taktwerk's four levels map to DEBUG, INFO, WARN and ERROR; a value outside taktwerk's enumeration gives kError.
[[nodiscard]] constexpr Level from_takt(const takt::LogLevel level) noexcept {
    Level result{Level::kError};
    switch (level) {
        case takt::LogLevel::kDebug:
            result = Level::kDebug;
            break;
        case takt::LogLevel::kInfo:
            result = Level::kInfo;
            break;
        case takt::LogLevel::kWarning:
            result = Level::kWarn;
            break;
        case takt::LogLevel::kError:
            result = Level::kError;
            break;
    }
    return result;
}

/// Reads a level name, as a command-line option gives it (`--level=warn`).
///
/// The whole of @p text must be one of these words, compared without regard to ASCII case (no spaces, no
/// other characters):
/// | Words                                  | Level  |
/// |----------------------------------------|--------|
/// | `trace`, `trc`                         | kTrace |
/// | `debug`, `dbg`                         | kDebug |
/// | `info`, `information`, `inf`           | kInfo  |
/// | `warn`, `warning`, `wrn`               | kWarn  |
/// | `error`, `err`                         | kError |
/// | `fatal`, `critical`, `crit`, `ftl`     | kFatal |
/// @return kOk and @p level set; kInvalidArgument for any other text, the empty text included (@p level is
///         then left untouched).
[[nodiscard]] takt::Status parse_level(std::string_view text, Level& level) noexcept;

/// How many bytes at the start of a line detect_level() looks at.
inline constexpr std::size_t kDetectWindow{96U};

/// Finds the level of a line of text that another program wrote (`logwerk tail`, the bridge from
/// taktwerk's logger).
///
/// Only the first kDetectWindow bytes of @p line are examined (fewer if the line is shorter). In them, the
/// **words** are the maximal runs of ASCII letters (A–Z, a–z); every other byte separates words. A word that
/// the end of the window cuts (the byte after the window is a letter) is not a word: "errata" cut to "err" decides
/// nothing. The words are examined from left to right, and the first one that is one of the following decides,
/// compared without regard to ASCII case:
/// - any word of the parse_level() table of length 3 or more (`warning`, `ERR`, `Info`, `crit`, …);
/// - a single letter `T`, `D`, `I`, `W`, `E` or `F` (either case) **only** when it is enclosed exactly as
///   `[X]`, i.e. the byte before it is '[' and the byte after it is ']', both inside the window. So "[W] disk"
///   is kWarn but "W disk" and "a [we] b" decide nothing.
/// Any other word is skipped. Examples: "12:00:01 WARN disk 91%" → kWarn; "[error] x" → kError;
/// "Information: ready" → kInfo; "2026-11-24T10:00:00Z E [F] boom" → kFatal (the lone `E` and `T`, `Z` are
/// not enclosed in brackets, so `[F]` is the first that decides); "errors: 0" → @p fallback ("errors" is not
/// a listed word); "" → @p fallback.
/// @return the level found, or @p fallback when no word decides.
[[nodiscard]] Level detect_level(std::string_view line, Level fallback) noexcept;

}  // namespace logw

#endif  // LOGW_LEVEL_LEVEL_HPP
