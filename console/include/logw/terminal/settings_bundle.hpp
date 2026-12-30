/// @file settings_bundle.hpp
/// @brief Every setting of logwerk-gui in one file, to take to another machine (the user's request, 2026-12-16): the
///        files of the user's settings folder (user_gui_config_path()'s folder) packed together by Export and
///        unpacked there by Import.
///
/// What a bundle can hold, by part (a whitelist: nothing else is written by an import):
/// | Part            | Files in the settings folder                 | Notes                                        |
/// |-----------------|----------------------------------------------|----------------------------------------------|
/// | kSettingsFile   | `logwerk-gui.conf`                            | its `ssh.password` lines are left out        |
/// | kProfiles       | `profiles/<name>.conf`                       | names as valid_profile_name()                |
/// | kCommands       | `commands.conf` (kSavedCommandsFile)         | the Command fields' saved commands           |
/// | kEditors        | `editors.conf`                               | Edit file's "Open with" editors              |
/// | kLevels         | `logwerk-levels.conf` (kDefaultLevelsFile)    |                                              |
/// | kFormat         | `logwerk-format.conf` (kDefaultFormatFile)    |                                              |
/// | kAppearance     | `appearance.conf`                            | the theme, colours and font in use           |
/// | kThemes         | `themes/<name>.theme`                        | names as valid_profile_name()                |
/// | kLayout         | `layout.ini`                                 | the sections' places                         |
/// Never in a bundle: a password (the credential store keeps them), known_hosts (OpenSSH's), the files the settings
/// name elsewhere (a banner picture, a FIGlet font, gdb's symbols), Edit file's copies, the debugging run's files.
///
/// **The bundle's text** (format_settings_bundle(), parse_settings_bundle()): lines of headers, each file's bytes
/// exactly as they are after its header, so any file (CRLF, no last line break) comes back byte for byte:
/// @code
///   # logwerk settings, made by logwerk-gui's Export settings. Import them on another machine with its ...
///   logwerk-settings 1
///   file 31 commands.conf
///   local.saved-command = make all
///
///   file 24 profiles/board A.conf
///   ssh.host = 192.168.1.10
///
///   end
/// @endcode
/// - Before `logwerk-settings`, and between files, empty lines and lines starting with '#' are skipped; a UTF-8 BOM
///   at the start is skipped. A line ends at '\n'; a '\r' before it is removed (headers only).
/// - `logwerk-settings <version>`: the first other line; version kSettingsBundleVersion. Another number is
///   kNotSupported (a newer logwerk made it).
/// - `file <size> <path>`: size in decimal digits (1 … 7 of them, at most kMaxBundleFileBytes), one space, the path
///   (the rest of the line: it may hold spaces), which settings_bundle_part() must accept; then exactly size bytes,
///   then a '\n' (written after every file, so that the next header starts a line).
/// - `end`: the last line; what follows it is ignored. A text without it was cut short: kInvalidArgument.
/// - At most kMaxBundleFiles files, no path twice, the text at most kMaxBundleBytes.
///
/// Consumer side (application code): heap within the limits above; the file functions block.

#ifndef LOGW_TERMINAL_SETTINGS_BUNDLE_HPP
#define LOGW_TERMINAL_SETTINGS_BUNDLE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "takt/core/status.hpp"

namespace logw {

/// The kinds of file a bundle holds, in the order Export lists them.
enum class SettingsPart : std::uint8_t {
    kSettingsFile,
    kProfiles,
    kCommands,
    kEditors,
    kLevels,
    kFormat,
    kAppearance,
    kThemes,
    kLayout,
};
inline constexpr std::size_t kSettingsPartCount{9U};
/// Which parts to export or import, indexed by SettingsPart.
using SettingsParts = std::array<bool, kSettingsPartCount>;
inline constexpr SettingsParts kAllSettingsParts{{true, true, true, true, true, true, true, true, true}};

/// The version written and read.
inline constexpr std::uint32_t kSettingsBundleVersion{1U};
/// Most files in a bundle; largest file; largest bundle text.
inline constexpr std::size_t kMaxBundleFiles{256U};
inline constexpr std::size_t kMaxBundleFileBytes{1048576U};
inline constexpr std::size_t kMaxBundleBytes{16777216U};
/// Most entries looked at in `profiles` or `themes` while collecting (more are left out).
inline constexpr std::size_t kMaxBundleFolderEntries{1000U};
/// The name Export suggests.
inline constexpr std::string_view kSettingsBundleFile{"logwerk-settings.txt"};

/// One file: its path in the settings folder ('/' separated, as settings_bundle_part() accepts) and its bytes.
struct BundleFile final {
    std::string path{};
    SettingsPart part{SettingsPart::kSettingsFile};
    std::string bytes{};
};

/// The files, in the order they were collected or read.
struct SettingsBundle final {
    std::vector<BundleFile> files{};
};

/// The part's name for people ("Profiles", "Settings file (logwerk-gui.conf)", ...).
[[nodiscard]] std::string_view settings_part_label(SettingsPart part) noexcept;

/// The part of index @p index (< kSettingsPartCount).
[[nodiscard]] SettingsPart settings_part_at(std::size_t index) noexcept;

/// Whether @p path is one of the table's files; if so its part in @p part. A name in `profiles/` or `themes/` must
/// be valid_profile_name() before its extension; nothing else (no other folder, no "..", no '\', no absolute path).
[[nodiscard]] bool settings_bundle_part(std::string_view path, SettingsPart& part) noexcept;

/// How many files of each part @p bundle holds.
[[nodiscard]] std::array<std::size_t, kSettingsPartCount> count_parts(const SettingsBundle& bundle) noexcept;

/// Reads the files of the @p parts ticked from the settings folder @p folder into @p bundle (replaced): the single
/// files that exist (a missing one is left out), then the profiles and the themes whose names are valid, sorted by
/// name; each read with takt::read_file() (byte for byte). `logwerk-gui.conf` loses its lines whose key is
/// `ssh.password` (any spaces around it).
/// @return kOk (possibly no file); kResourceLimit for a file above kMaxBundleFileBytes, more than kMaxBundleFiles
///         files or more than kMaxBundleBytes in all; kInvalidArgument for an empty @p folder; a file's read error
///         other than kNotFound. On error @p bundle is left as it was.
[[nodiscard]] takt::Status collect_settings(const std::string& folder, const SettingsParts& parts,
                                            SettingsBundle& bundle) noexcept;

/// The bundle's text (the syntax above), with a comment line first.
/// @return kOk and @p text; kInvalidArgument for a path settings_bundle_part() refuses or a path twice;
///         kResourceLimit for more than kMaxBundleFiles files, a file above kMaxBundleFileBytes, or a text above
///         kMaxBundleBytes. On error @p text is left as it was.
[[nodiscard]] takt::Status format_settings_bundle(const SettingsBundle& bundle, std::string& text) noexcept;

/// Reads a bundle's text (the syntax above) into @p bundle (replaced).
/// @param error_line set to the 1-based line of the error (the header line of a file whose bytes are cut short), or
///        0 (no error, or the text's size).
/// @return kOk; kResourceLimit for a text above kMaxBundleBytes (line 0), a file above kMaxBundleFileBytes or more
///         than kMaxBundleFiles files; kNotSupported for another version; kInvalidArgument for any other error. On
///         error @p bundle is left as it was.
[[nodiscard]] takt::Status parse_settings_bundle(std::string_view text, SettingsBundle& bundle,
                                                 std::size_t& error_line) noexcept;

/// A file of a bundle that its reader would refuse, or that does something worth knowing at the next start.
struct BundleNote final {
    std::string path{};
    std::string text{};   ///< What it is, in words ("line 3: ...", "starts the command ... when logwerk-gui opens").
    bool problem{false};  ///< The file would be refused (else it is a warning only).
};

/// Checks the files of @p bundle with their own readers, as logwerk-gui would read them from @p folder: the settings
/// syntax (logwerk-gui.conf, the profiles, commands.conf: parse_gui_config()), editors.conf (parse_editors()),
/// logwerk-levels.conf (parse_levels()) and logwerk-format.conf (parse_line_format(), with the bundle's levels, or the
/// built-in levels when it has none). Also notes a settings file that runs something when logwerk-gui opens
/// (local.run, ssh.connect) and the editors it names (programs started by Open with). appearance.conf, the themes
/// and layout.ini are not checked (logwerk-gui reports a bad one at start and goes on).
/// @return the notes, in the bundle's order (empty: nothing to say).
[[nodiscard]] std::vector<BundleNote> check_settings_bundle(const SettingsBundle& bundle,
                                                            const std::string& folder) noexcept;

/// Writes the files of the @p parts ticked of @p bundle into the settings folder @p folder (each replaced with
/// takt::write_file_atomically(), the folders `profiles` and `themes` made when missing); the other files of the
/// folder are kept (a profile or theme of another name stays).
/// @param written set to the number of files written.
/// @param failed set to the path of the file that failed ("" when none).
/// @return kOk; kInvalidArgument for an empty @p folder or a path settings_bundle_part() refuses (checked for every
///         file before any is written); the first write's error (the files before it stay written).
[[nodiscard]] takt::Status write_settings(const std::string& folder, const SettingsBundle& bundle,
                                          const SettingsParts& parts, std::size_t& written,
                                          std::string& failed) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_SETTINGS_BUNDLE_HPP
