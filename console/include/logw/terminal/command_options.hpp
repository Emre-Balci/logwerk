/// @file command_options.hpp
/// @brief What the commands of logwerk and logwerk-gui share: the banner options (a text file, a picture,
///        the built-in one or none), --format, the autosave options, standard input for `tail -`, and how a
///        snapshot is drawn.

#ifndef LOGW_TERMINAL_COMMAND_OPTIONS_HPP
#define LOGW_TERMINAL_COMMAND_OPTIONS_HPP

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "logw/level/level_set.hpp"
#include "logw/log/autosave.hpp"
#include "logw/log/line_format.hpp"
#include "logw/log/store.hpp"
#include "logw/terminal/browse.hpp"
#include "logw/terminal/picture.hpp"
#include "logw/terminal/view.hpp"
#include "logw/view/frame.hpp"
#include "logw/view/layout.hpp"
#include "takt/cli/command_line.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"

namespace logw::console {

/// The names of the banner options, for a command's list of known options.
inline constexpr std::array<std::string_view, 8U> kBannerOptionNames{{"banner", "banner-image", "banner-rows",
                                                                      "banner-text", "banner-font", "banner-spacing",
                                                                      "banner-ink", "banner-layout"}};

/// The names of the autosave options (read_autosave()), for a command's list of known options.
inline constexpr std::array<std::string_view, 5U> kAutoSaveOptionNames{
    {"autosave", "autosave-every", "autosave-new-file", "autosave-levels", "autosave-levels-only"}};

/// The names of the options of the logs' keys (read_browse_options()), for a command's list of known options.
inline constexpr std::array<std::string_view, 6U> kBrowseOptionNames{
    {"search", "match-case", "filter", "filter-out", "hide-levels", "export"}};

/// Reads the banner options into @p view: --banner=<file>|none (a text file), or --banner-text with --banner-font,
/// --banner-spacing and --banner-ink (text_banner.hpp), into its banner (the built-in one when neither is given and
/// there is no picture); --banner-image with --banner-rows into @p picture, which is created here and must outlive
/// the view, and its banner_maker — the text, if any, then goes with the picture (PictureBanner::set_text()), where
/// --banner-layout=right|below|above says (right by default). Writes an error line on a bad option.
/// @return kOk; kInvalidArgument for a bad option or both --banner and --banner-text; the banner file's, the
///         picture's or the text banner's error.
[[nodiscard]] takt::Status read_banner_options(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                                               ViewOptions& view, std::unique_ptr<PictureBanner>& picture) noexcept;

/// Draws one screen of @p size from @p store as plain text lines on @p out (a snapshot: no colour, offset 0),
/// with the banner that @p view's banner_maker makes for that size, if it has one.
[[nodiscard]] takt::Status print_screen(const LogStore& store, const ViewOptions& view, Size size,
                                        const takt::CommandOutput& out) noexcept;

/// Whether the environment variable @p name is set to a non-empty value (NO_COLOR, https://no-color.org).
[[nodiscard]] bool environment_is_set(const char* name) noexcept;

/// --levels=<file>|none into @p levels (level_set.hpp; none: the built-in levels); without the option,
/// kDefaultLevelsFile in the working directory when it exists. Writes "error: levels file <path>[,
/// line N]: <status>" on an error.
/// @return kOk (also for none, or no file); load_levels()'s error.
[[nodiscard]] takt::Status read_levels(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                                       LevelSet& levels) noexcept;

/// --format=<file>|none into @p format, whose levels are @p levels (also without a format file: the guess uses
/// them); without the option, kDefaultFormatFile in the working directory when it exists. Writes
/// "error: format file <path>[, line N]: <status>" on an error. @p used_path (when not nullptr) is set to the file it
/// read, also when it could not be used (so that it can be corrected), or "" for none.
/// @return kOk (also for none, or no file); load_line_format()'s error.
[[nodiscard]] takt::Status read_format(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                                       const LevelSet& levels, LineFormat& format,
                                       std::string* used_path = nullptr) noexcept;

/// --level=<name>: the lowest level shown, by @p levels' order (a name or word of LevelSet::find()), as the bits of
/// the levels from it up (LevelSet::mask_from()) in @p mask; without the option, every level (levels.mask()).
/// Writes "error: --level must be one of: <names>" for a level not in use.
/// @return kOk; kInvalidArgument for an unknown level.
[[nodiscard]] takt::Status read_min_level(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                                          const LevelSet& levels, std::uint32_t& mask) noexcept;

/// --autosave=<file> [--autosave-every=N] [--autosave-new-file] [--autosave-levels=<level>,...]
/// [--autosave-levels-only] into @p config (log/autosave.hpp): the main file; N, the lines of a batch (default
/// 1000); a new numbered file for each batch instead of appending to one; the levels that get a file of their own,
/// separated by commas (names or words of @p levels, LevelSet::find(), in any case; spaces around them are ignored);
/// no main file. Without --autosave, or with --autosave=none, @p config is left as it is and the others are not
/// read. Writes "error: --<option> ..." on a bad option.
/// @return kOk; kInvalidArgument for an empty --autosave=, --autosave-every outside 1 … kMaxAutoSaveEvery, a level
///         not in use, or --autosave-levels-only without a level; kResourceLimit for a path longer than
///         kMaxAutoSavePathBytes. On error @p config is left as it is.
[[nodiscard]] takt::Status read_autosave(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                                         const LevelSet& levels, AutoSaveConfig& config) noexcept;

/// Starts @p autosave with @p config when config.path is set (else does nothing); writes "error: autosave: <status>"
/// when it cannot start.
/// @return kOk; AutoSave::start()'s errors.
[[nodiscard]] takt::Status start_autosave(const AutoSaveConfig& config, const takt::CommandOutput& out,
                                          AutoSave& autosave) noexcept;

/// When @p autosave was started (its config().path is set): stops it (AutoSave::stop(), so what has gathered is
/// written), then writes on @p out "autosave: <N> lines saved, last file <file>" (saved_lines(), last_file()), or
/// "autosave: no lines saved" when no file was written, or, when a file error stopped it (now or before),
/// "error: autosave stopped (<status>): <file>".
/// @return kOk; that file error.
[[nodiscard]] takt::Status finish_autosave(AutoSave& autosave, const takt::CommandOutput& out) noexcept;

/// --search=<text> [--match-case] [--filter] [--filter-out=<text>]... [--hide-levels=<level>,...]
/// [--export=<file>] into @p settings (browse.hpp): the text searched for (marked, its newest match shown); match
/// case; only the lines with it shown; words that hide the lines containing them anywhere (the option may be given
/// up to kMaxFilterOuts times; each without regard to case, or with it under --match-case); the levels hidden (names
/// or words of @p levels, LevelSet::find(), separated by commas); a file the lines shown are written to when the
/// command ends (.csv: CSV, else text). Writes "error: --<option> ..." on a bad option.
/// @return kOk; kInvalidArgument for an empty --search=, --filter-out= or --export=, --filter without --search, or
///         a level not in use; kResourceLimit for a text longer than kMaxFilterTextBytes, a path longer than
///         kMaxExportPathBytes, or more than kMaxFilterOuts words. On error @p settings is left as it is.
[[nodiscard]] takt::Status read_browse_options(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                                               const LevelSet& levels, BrowseSettings& settings) noexcept;

/// After the view or a snapshot: when @p browser exported at exit (LogBrowser::export_at_exit()), writes on @p out
/// "export: <N> lines to <file>", or "error: export to <file>: <status>".
/// @return kOk; that error.
[[nodiscard]] takt::Status finish_export(const LogBrowser& browser, std::string_view path,
                                         const takt::CommandOutput& out) noexcept;

/// Whether standard input is a terminal (then `tail -` has nothing to read: it needs a pipe or a file).
[[nodiscard]] bool standard_input_is_terminal() noexcept;

/// Makes @p file read standard input (it takes the descriptor or handle; release() it before @p file is
/// destroyed, so that standard input stays open).
[[nodiscard]] takt::Status adopt_standard_input(takt::File& file) noexcept;

/// "<columns>x<rows>", each 1 … the frame's limits.
[[nodiscard]] bool parse_size(std::string_view text, Size& size) noexcept;

}  // namespace logw::console

#endif  // LOGW_TERMINAL_COMMAND_OPTIONS_HPP
