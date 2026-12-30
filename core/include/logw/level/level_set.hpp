/// @file level_set.hpp
/// @brief The levels in use: the six built-in ones, any of them removed, and the user's own levels, with the
///        words that find them in a line of text and how they look. Read from a levels file.
///
/// A **levels file** (`logwerk-levels.conf`), for example:
/// @code
///   # Lowest to highest severity: the header's rows and the filters follow this order.
///   level = DEBUG
///   level = INFO
///   level = NOTICE
///   level = WARN
///   level = ERROR
///   level = AUDIT
///   words.NOTICE    = note, ntc
///   color.NOTICE    = #4FC1E9
///   terminal.NOTICE = bright-cyan
///   terminal.AUDIT  = black on yellow
///   emphasis.AUDIT  = yes
///   default         = INFO
///   removed         = hide
/// @endcode
/// TRACE and FATAL are not listed, so they are removed; NOTICE and AUDIT are new.
///
/// **Ids.** A level is a Level value (level.hpp) used as an id from 0 to kMaxLevels - 1. The built-in levels
/// keep their ids 0 … 5 whether they are listed or not, so that `log.info()`, `Level::kWarn` and taktwerk's bridge
/// work unchanged; the user's levels get the ids 6, 7, … (custom_level(0), custom_level(1), …) in the order they
/// first appear in the file. A program logging a level of its own uses that id: `log.log(custom_level(0), …)`.
///
/// **Syntax** (parse_levels()). That of the other files of logwerk's (line_format.hpp, gui_config.hpp): the text is
/// split into lines at '\n', a '\r' before it removed; leading and trailing spaces and tabs removed; empty lines and
/// lines starting with '#' ignored; otherwise `key = value`, both trimmed, neither empty. Line numbers count from 1.
/// - `level = NAME`: adds a level, after those before it. NAME is 1 … kMaxLevelNameBytes ASCII letters, kept in
///   upper case. The names TRACE, DEBUG, INFO, WARN, ERROR and FATAL (any case) are the built-in levels; any other
///   name is a new level. A name listed twice is an error; more than kMaxLevels levels, or more than
///   kMaxCustomLevels new levels, is kResourceLimit.
/// - `words.NAME = w1, w2, …`: more words that find the level in a line (find(), detect()), after its name and, for
///   a built-in level, its built-in words (parse_level()'s table). Each word 1 … kMaxLevelWordChars ASCII letters;
///   at most kMaxExtraLevelWords per level (kResourceLimit above). Several lines add up.
/// - `color.NAME = #RRGGBB`: the level's colour in logwerk-gui (six hexadecimal digits, any case). Without it a
///   built-in level takes the theme's colour for it and a new level the n-th colour of a palette of this file's.
/// - `terminal.NAME = <colour> [on <colour>] [bold] [dim]`: the level's name's style in logwerk. A colour is
///   `default`, `black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`, `white`, or one of them after `bright-`
///   (`bright-black` … `bright-white`), any case; words separated by spaces or tabs, in this order, each at most
///   once. Without it a built-in level keeps its built-in style (style.hpp) and a new level is plain.
/// - `emphasis.NAME = yes|no` (also true/false, on/off, 1/0): whether the level's messages stand out as ERROR's and
///   FATAL's do (logwerk: in the level's colour, see message_style(); logwerk-gui: the row tinted). Default:
///   yes for ERROR and FATAL, no for the others.
/// - `default = NAME`: the level of a line whose level is not found (detect() finds no word). Default: INFO if it
///   is listed, else the first level listed.
/// - `removed = hide|default`: what happens to a record of a level that is not listed (a removed built-in level,
///   or an id the file does not define): `hide` (the default) drops it — it is neither counted nor shown —, and
///   `default` turns it into a record of the `default` level.
/// - In `words.`, `color.`, `terminal.`, `emphasis.` and `default`, NAME must be a level listed somewhere in the file
///   (before or after the line). `default` and `removed` at most once; `color.`, `terminal.` and `emphasis.` at
///   most once per level. Any other key is an error.
/// - Every word (names and words of the listed levels) is different from every other, compared without regard to
///   ASCII case: a word given twice is an error. The built-in words of a removed level do not count.
/// - A file with no `level` line is an error (error_line 0).
///
/// Consumer side. A LevelSet is a plain value without heap (fixed arrays): copy it freely.

#ifndef LOGW_LEVEL_LEVEL_SET_HPP
#define LOGW_LEVEL_LEVEL_SET_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/level/level.hpp"
#include "logw/view/style.hpp"
#include "takt/containers/static_string.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// Limits of a levels file and of a LevelSet.
inline constexpr std::size_t kMaxLevelNameBytes{12U};
inline constexpr std::size_t kMaxLevelWordChars{16U};
inline constexpr std::size_t kMaxExtraLevelWords{8U};
inline constexpr std::size_t kMaxLevelsFileBytes{16384U};

/// The levels file looked for in the working directory (logwerk) and in the user's settings folder
/// (logwerk-gui) when none is named.
inline constexpr std::string_view kDefaultLevelsFile{"logwerk-levels.conf"};

/// What happens to a record whose level is not in the set.
enum class RemovedLevels : std::uint8_t {
    kHide,     ///< Dropped: neither counted nor shown.
    kDefault,  ///< Turned into a record of the set's default level.
};

/// A colour of logwerk-gui, 0xRRGGBB.
struct LevelColor final {
    bool set{false};  ///< false: the theme's colour (a built-in level) or the palette's (a new one).
    std::uint32_t rgb{0U};
};

/// One level's description.
struct LevelInfo final {
    takt::StaticString<kMaxLevelNameBytes> name;  ///< Upper case ASCII letters; empty: no level has this id.
    /// Words beyond the name (and, for a built-in level, beyond its built-in words), lower case.
    std::array<takt::StaticString<kMaxLevelWordChars>, kMaxExtraLevelWords> words{};
    std::size_t word_count{0U};
    Style style{};         ///< The name's style in the terminal.
    bool emphasis{false};  ///< Messages stand out (see the file's `emphasis.`).
    LevelColor color{};    ///< logwerk-gui's colour.
};

/// The levels in use, in order of severity (lowest first).
class LevelSet final {
public:
    /// An empty set: no level. Use builtin_levels() or parse_levels() to get a usable one.
    LevelSet() noexcept = default;

    /// Number of levels in use, 1 … kMaxLevels (0 only for a default-constructed set).
    [[nodiscard]] std::size_t size() const noexcept;

    /// The level at position @p order, 0 = the lowest. @pre order < size(); out of range gives default_level().
    [[nodiscard]] Level at(std::size_t order) const noexcept;

    /// Whether @p level is in use.
    [[nodiscard]] bool contains(Level level) const noexcept;

    /// The position of @p level in at()'s order, or size() when it is not in use.
    [[nodiscard]] std::size_t order_of(Level level) const noexcept;

    /// The description of the level with id @p level, in use or not (a removed built-in level keeps its built-in
    /// description; an id nothing defines has an empty name). An id ≥ kMaxLevels gives an empty description.
    [[nodiscard]] const LevelInfo& info(Level level) const noexcept;

    /// info(level).name, or "?" when it is empty.
    [[nodiscard]] std::string_view name(Level level) const noexcept;

    /// The widest name in use, in characters (at least 1; 0 for an empty set). The terminal pads names to it.
    [[nodiscard]] std::size_t name_width() const noexcept;

    /// The style of a message of @p level in the terminal: plain unless info(level).emphasis; then for ERROR
    /// bright red, for FATAL bright red and bold (style.hpp's message_style()), and for any other level the
    /// foreground of its name's style — or its background, when the name has one — with the name's bold.
    [[nodiscard]] Style message_style(Level level) const noexcept;

    [[nodiscard]] Level default_level() const noexcept;
    [[nodiscard]] RemovedLevels removed() const noexcept;

    /// What a record of @p level becomes: @p level itself when it is in use; else, by removed(), nothing (false)
    /// or default_level().
    /// @return true and @p out set when the record is kept; false when it is dropped.
    [[nodiscard]] bool route(Level level, Level& out) const noexcept;

    /// Bit i set for every id i in use. For Logger::set_enabled_levels().
    [[nodiscard]] std::uint32_t mask() const noexcept;

    /// Bits of the levels in use at @p level's position or above it (all of them if @p level is not in use).
    [[nodiscard]] std::uint32_t mask_from(Level level) const noexcept;

    /// The level @p word names, compared without regard to ASCII case: the name or a word of a level in use, a
    /// built-in word of a built-in level in use, or — only when none of those matches — a name or built-in word
    /// of a removed built-in level (so that its lines can be hidden).
    /// @return true and @p level set; false (level untouched) for any other text, the empty text included.
    [[nodiscard]] bool find(std::string_view word, Level& level) const noexcept;

    /// detect_level()'s rules (level.hpp) with this set's words: in the first kDetectWindow bytes of @p line, the
    /// first run of ASCII letters that decides (a run the window cuts decides nothing). A run of 3 or more letters
    /// decides when find() knows it; a run of 1 or 2 letters only when it is enclosed exactly in "[…]" and is then a
    /// built-in letter (`[W]`: T, D, I, W, E, F for the built-in levels, through find()'s order of preference) or a
    /// word of a level in use.
    /// @return true and @p level set when a word decides; false (level untouched) otherwise.
    [[nodiscard]] bool detect(std::string_view line, Level& level) const noexcept;

    /// For parse_levels() and the GUI's Levels editor: replaces the whole set. @p order lists @p count ids
    /// (lowest first); @p infos describes every id (built-in ids not in @p order keep their built-in description).
    /// @return kOk; kInvalidArgument if count is 0 or above kMaxLevels, an id is out of range, listed twice or has
    ///         an empty name, @p fallback is not listed, or two words of the listed levels are equal (the set is
    ///         then left as it was).
    [[nodiscard]] takt::Status assign(const std::array<LevelInfo, kMaxLevels>& infos,
                                      const std::array<Level, kMaxLevels>& order, std::size_t count, Level fallback,
                                      RemovedLevels removed) noexcept;

private:
    std::array<LevelInfo, kMaxLevels> infos_{};
    std::array<Level, kMaxLevels> order_{};
    std::size_t size_{0U};
    Level default_{Level::kInfo};
    RemovedLevels removed_{RemovedLevels::kHide};
};

/// The six built-in levels, TRACE … FATAL, with their built-in styles, ERROR and FATAL emphasised, default INFO,
/// removed = hide. What logwerk uses without a levels file.
[[nodiscard]] const LevelSet& builtin_levels() noexcept;

/// The description of built-in level @p level (name, built-in style, emphasis for ERROR and FATAL, no extra words,
/// no colour). @pre level_index(level) < kLevelCount.
[[nodiscard]] LevelInfo builtin_level_info(Level level) noexcept;

/// The n-th colour of the palette for new levels without `color.` (n counts from 0 and wraps around): colours drawn
/// for this project, legible on dark and light backgrounds.
[[nodiscard]] std::uint32_t palette_color(std::size_t n) noexcept;

/// Parses the text of a levels file (syntax above) into @p levels.
/// @param error_line set to the 1-based line of an error, or 0 (no error, or one not tied to a line).
/// @return kOk and @p levels replaced; kResourceLimit for text above kMaxLevelsFileBytes (line 0), more than
///         kMaxLevels levels or kMaxCustomLevels new levels, a name or word above its length, or too many words
///         for a level; kInvalidArgument for any other error. On error @p levels is left untouched.
[[nodiscard]] takt::Status parse_levels(std::string_view text, LevelSet& levels, std::size_t& error_line) noexcept;

/// Writes @p levels as a levels file that parse_levels() reads back the same: a comment line "# logwerk levels,
/// lowest to highest", the `level` lines in order, then for each level in order its `words.` (only when it has
/// extra words, joined by ", "), `color.` (only when set, "#RRGGBB" upper case), `terminal.` (only when it differs
/// from the built-in style of a built-in level, or is not plain for a new one) and `emphasis.` (only when it
/// differs from the default) lines, then `default` and `removed`. Each line "key = value\n".
void format_levels(const LevelSet& levels, std::string& out) noexcept;

/// The text of a `terminal.` value for @p style ("bright-cyan", "black on yellow bold", "default"), as parsed.
[[nodiscard]] std::string format_terminal_style(const Style& style) noexcept;

/// Reads the file @p path (takt::read_text_file() into kMaxLevelsFileBytes + 1 bytes) and parses it.
/// @return kOk; kResourceLimit for a larger file; the file errors (kNotFound, …) with error_line 0;
///         parse_levels()'s errors. On error @p levels is left untouched.
[[nodiscard]] takt::Status load_levels(const char* path, LevelSet& levels, std::size_t& error_line) noexcept;

/// Writes format_levels(@p levels) to the file @p path (takt::write_file(), 0644), creating its directory first
/// if it is missing.
/// @return kOk; kInvalidArgument for a null path; write_file()'s errors.
[[nodiscard]] takt::Status save_levels(const char* path, const LevelSet& levels) noexcept;

}  // namespace logw

#endif  // LOGW_LEVEL_LEVEL_SET_HPP
