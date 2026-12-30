/// @file gui_config.hpp
/// @brief logwerk-gui's settings file: the banner, the format file, the history, a default command on this machine,
///        default SSH fields and autosave, used at start when given (command-line options win over it).
///
/// @code
///   # logwerk-gui.conf
///   # A text in big letters as the built-in "LOGWERK" banner (or: banner = a text file or none), and a picture
///   # with it, the text right of, below or above it. banner-font = logwerk (the default), block, big, or a
///   # FIGlet font file.
///   banner-text    = MY SERVICE
///   banner-font    = logwerk
///   banner-spacing = 1
///   banner-image   = logo.png
///   banner-layout  = right
///   banner-rows  = 8
///   format       = my-format.conf
///   history      = 20000
///   # Shown in "On this machine"; local.run = yes starts it when the window opens.
///   local.command = make all
///   local.run     = no
///   # The Command fields' lists, one line a command (as many as needed).
///   local.saved-command = make all
///   local.saved-command = ./build/app --verbose
///   # Shown in "Over SSH"; ssh.connect = yes connects and runs ssh.command when the window opens.
///   ssh.host     = 192.168.1.10
///   ssh.port     = 22
///   ssh.user     = me
///   # Better: leave the password out and tick "Remember password" once.
///   ssh.password = secret
///   ssh.command  = tail -f /var/log/syslog
///   ssh.connect  = no
///   ssh.saved-command = tail -f /var/log/syslog
///   ssh.saved-command = journalctl -f
///   # Shown in "File transfer" (Upload, Download, Edit file).
///   transfer.upload-folder = /opt/app
///   transfer.download-file = /var/log/app.log
///   # Saves every line that arrives, every autosave.every lines (log/autosave.hpp); autosave.levels gives those
///   # levels a file of their own too (logs/app.ERROR.txt).
///   autosave            = logs/app.txt
///   autosave.every      = 1000
///   autosave.new-file   = no
///   autosave.levels     = ERROR, WARN
///   autosave.levels-only = no
///   # Shown in "Debug over SSH" (gdb.hpp): the program on the server, gdb and the symbols here.
///   debug.program   = /opt/app/bin/app
///   debug.arguments = --config /etc/app.conf
///   debug.folder    = /opt/app
///   debug.gdbserver = gdbserver
///   debug.gdb       = gdb-multiarch
///   debug.symbols   = build/arm/app
///   debug.sysroot   = sysroot/arm
///   debug.command   = set substitute-path /build/app /home/me/app
///   debug.core      = /var/crash/core.app
/// @endcode
///
/// **Syntax** (parse_gui_config()), as format files (log/line_format.hpp): lines split at '\n', a '\r' before it
/// removed; leading and trailing spaces and tabs removed; empty lines and lines starting with '#' ignored; otherwise
/// `key = value` split at the first '=', both trimmed; an empty key is an error, an empty value is allowed only where
/// noted. The keys and their values:
/// | Key             | Value                                                  | Field                      |
/// |-----------------|--------------------------------------------------------|----------------------------|
/// | `banner`        | a file, or `none`                                      | banner / banner_none       |
/// | `banner-image`  | a picture file                                         | banner_image               |
/// | `banner-rows`   | 1 … 64                                                 | banner_rows                |
/// | `banner-text`   | a text, 1 … kMaxBannerTextBytes bytes                  | banner_text                |
/// | `banner-font`   | `logwerk`, `block`, `big`, or a FIGlet font file        | banner_font                |
/// | `banner-spacing`| 0 … 8                                                  | banner_spacing, has_spacing|
/// | `banner-ink`    | one character, not a space                             | banner_ink                 |
/// | `banner-layout` | `right`, `below` or `above` (any ASCII case)           | banner_layout              |
/// | `format`        | a file, or `none`                                      | format / format_none       |
/// | `levels`        | a levels file (level_set.hpp), or `none`               | levels / levels_none       |
/// | `history`       | 1 … 1000000                                            | history                    |
/// | `local.command` | a command, 1 … kMaxCommandBytes bytes                  | local_command              |
/// | `local.run`     | a boolean                                              | local_run                  |
/// | `ssh.host`      | 1 … kMaxHostBytes bytes, no spaces                     | ssh_host                   |
/// | `ssh.port`      | 1 … 65535                                              | ssh_port                   |
/// | `ssh.user`      | 1 … kMaxUserBytes bytes, no spaces                     | ssh_user                   |
/// | `ssh.password`  | 0 … kMaxPasswordBytes bytes (empty allowed)            | ssh_password, has_password |
/// | `ssh.command`   | a command, 1 … kMaxCommandBytes bytes                  | ssh_command                |
/// | `ssh.connect`   | a boolean                                              | ssh_connect                |
/// | `local.saved-command` | a command, 1 … kMaxCommandBytes bytes; repeatable | local_saved                 |
/// | `ssh.saved-command`   | a command, 1 … kMaxCommandBytes bytes; repeatable | ssh_saved                   |
/// | `autosave`      | a file (1 … kMaxAutoSavePathBytes bytes), or `none`    | autosave                   |
/// | `autosave.every`| 1 … kMaxAutoSaveEvery                                  | autosave_every             |
/// | `autosave.new-file` | a boolean                                          | autosave_new_file          |
/// | `autosave.levels` | level names separated by commas, 1 … kMaxAutoSaveLevelsBytes bytes | autosave_levels |
/// | `autosave.levels-only` | a boolean                                       | autosave_levels_only       |
/// | `debug.program`   | a path on the server, 1 … kMaxDebugPathBytes bytes   | debug_program              |
/// | `debug.arguments` | 0 … kMaxDebugArgumentsBytes bytes (empty allowed)    | debug_arguments            |
/// | `debug.folder`    | a path on the server, 1 … kMaxDebugPathBytes bytes   | debug_folder               |
/// | `debug.gdbserver` | a command line, 1 … kMaxDebugToolBytes bytes         | debug_gdbserver            |
/// | `debug.gdb`       | a command line, 1 … kMaxDebugToolBytes bytes         | debug_gdb                  |
/// | `debug.symbols`   | a file here, 1 … kMaxDebugPathBytes bytes            | debug_symbols              |
/// | `debug.sysroot`   | a folder here, 1 … kMaxDebugPathBytes bytes          | debug_sysroot              |
/// | `debug.command`   | a gdb command, 1 … kMaxGdbCommandBytes bytes; repeatable | debug_commands         |
/// | `debug.core`      | a path on the server, 1 … kMaxRemotePathBytes bytes  | debug_core                 |
/// | `transfer.upload-file`   | a file here, 1 … kMaxLocalPathBytes bytes     | transfer_upload_file       |
/// | `transfer.upload-folder` | a folder on the server, 1 … kMaxRemotePathBytes bytes | transfer_upload_folder |
/// | `transfer.download-file` | a file on the server, 1 … kMaxRemotePathBytes bytes | transfer_download_file |
/// | `transfer.download-to`   | a file here, 1 … kMaxLocalPathBytes bytes     | transfer_download_to       |
/// | `transfer.edit-file`     | a file on the server, 1 … kMaxRemotePathBytes bytes | transfer_edit_file     |
/// - Keys are lower case exactly. Any other key, a key given twice (but the repeatable ones), or a value outside its
///   range is an error.
/// - Each `local.saved-command` and `ssh.saved-command` adds a command to its list, in order; one already in the list
///   is not added again, and more than kMaxSavedCommands in a list is kResourceLimit.
/// - Each `debug.command` adds a command to debug_commands, in order (the same command twice is kept twice: gdb runs
///   both); more than kMaxGdbCommands is kResourceLimit. The `debug.*` values (gdb.hpp's DebugSettings) are checked
///   for their length and, like every value, hold no '\0' (a line holds no '\r' or '\n'); a value longer than its
///   limit is kResourceLimit. `debug.symbols` or `debug.sysroot` with a '"' or a '%' is kInvalidArgument (gdb.hpp's
///   check_debug_settings()). The server's paths (`debug.program`, `debug.folder`, `debug.core`) are kept as they
///   are, never made absolute.
/// - Numbers are decimal digits only (no sign, no spaces inside).
/// - Booleans: `yes`, `no`, `true`, `false`, `on`, `off`, `1`, `0`, in any ASCII case.
/// - `banner` and `banner-text` together are an error (on the second of them); either may go with `banner-image`,
///   the text then drawn with the picture where `banner-layout` says.
/// - `banner-font` other than `logwerk`, `block` and `big` (any ASCII case) is a path, made absolute like the others.
/// - The values of `banner`, `banner-image`, `format`, `levels`, `autosave` (other than `none`), `debug.symbols`,
///   `transfer.upload-file`, `transfer.download-to`
///   and `debug.sysroot`, and a FIGlet `banner-font` are paths on this machine: one
///   that is not absolute — it does not start with '/' or '\', and its second character is not ':' — is taken
///   relative to @p base_directory, joined with a '/' (nothing is added when base_directory is empty).
/// - `autosave = none` is as if the key were left out. The names of `autosave.levels` are checked against the levels
///   in use where they are used (logwerk-gui's --autosave-levels), not here.
/// - A value's text is kept as it is (UTF-8), after trimming; `#` inside a value is part of it (comments are whole
///   lines only).
///
/// Consumer side; the password field is wiped with wipe() (credentials.hpp) by whoever is done with it.

#ifndef LOGW_TERMINAL_GUI_CONFIG_HPP
#define LOGW_TERMINAL_GUI_CONFIG_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/view/text_banner.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// The file logwerk-gui reads from the working directory when no --config is given.
inline constexpr std::string_view kGuiConfigFile{"logwerk-gui.conf"};

/// Largest settings file, in bytes.
inline constexpr std::size_t kMaxGuiConfigBytes{65536U};

/// Longest `autosave.levels` value, in bytes.
inline constexpr std::size_t kMaxAutoSaveLevelsBytes{1024U};

/// Most commands in each list of saved commands (`local.saved-command`, `ssh.saved-command`).
inline constexpr std::size_t kMaxSavedCommands{64U};

/// Longest path on this machine in a `transfer.*` key, in bytes (the GUI's fields hold 4095).
inline constexpr std::size_t kMaxLocalPathBytes{4095U};

/// The file logwerk-gui keeps the commands saved in the window in, in the user's settings folder.
inline constexpr std::string_view kSavedCommandsFile{"commands.conf"};

/// A setting that was not given keeps its default: an empty string, 0, false.
struct GuiConfig final {
    std::string banner{};
    bool banner_none{false};
    std::string banner_image{};
    std::uint32_t banner_rows{0U};
    std::string banner_text{};
    std::string banner_font{};  ///< As given ("logwerk", "block", "big"), or the FIGlet file's path.
    std::uint32_t banner_spacing{0U};
    bool has_spacing{false};  ///< banner-spacing was given (0 is a value).
    std::string banner_ink{};
    std::string banner_layout{};  ///< As given (right, below or above).
    std::string format{};
    bool format_none{false};
    std::string levels{};
    bool levels_none{false};
    std::size_t history{0U};
    std::string local_command{};
    bool local_run{false};
    std::string ssh_host{};
    std::uint16_t ssh_port{0U};
    std::string ssh_user{};
    std::string ssh_password{};
    bool has_password{false};  ///< ssh.password was given (it may be empty).
    std::string ssh_command{};
    bool ssh_connect{false};
    std::vector<std::string> local_saved{};  ///< The commands of "On this machine"'s list, in order.
    std::vector<std::string> ssh_saved{};    ///< The commands of "Over SSH"'s list, in order.
    std::string autosave{};                  ///< The main file; empty for none.
    std::uint32_t autosave_every{0U};        ///< 0: not given.
    bool autosave_new_file{false};
    std::string autosave_levels{};  ///< As given: names separated by commas.
    bool autosave_levels_only{false};
    std::string debug_program{};
    std::string debug_arguments{};
    bool has_debug_arguments{false};  ///< debug.arguments was given (it may be empty).
    std::string debug_folder{};
    std::string debug_gdbserver{};
    std::string debug_gdb{};
    std::string debug_symbols{};
    std::string debug_sysroot{};
    std::vector<std::string> debug_commands{};  ///< In order, as given.
    std::string debug_core{};
    // "File transfer" (transfer.*): this machine's paths made absolute like `banner`'s, the server's kept as given.
    std::string transfer_upload_file{};    ///< Upload: the file here.
    std::string transfer_upload_folder{};  ///< Upload: the folder on the server.
    std::string transfer_download_file{};  ///< Download: the server's file.
    std::string transfer_download_to{};    ///< Download: where it is saved here.
    std::string transfer_edit_file{};      ///< Edit file: the server's file.
};

/// Parses a settings file's text (the syntax above).
/// @param error_line set to the 1-based line of the error, or 0 (no error, or the text's size).
/// @return kOk and @p config replaced; kResourceLimit for text.size() > kMaxGuiConfigBytes (error_line 0) or a value
///         longer than its limit; kInvalidArgument for any other error. On error @p config is left untouched.
[[nodiscard]] takt::Status parse_gui_config(std::string_view text, std::string_view base_directory, GuiConfig& config,
                                            std::size_t& error_line) noexcept;

/// Applies one setting, @p key = @p value, to @p config with parse_gui_config()'s checks of that key (the value is
/// taken as given, not trimmed; a relative path stays relative). logwerk-gui's --ssh-* options use it, so that they
/// take what the settings file takes.
/// @return kOk and the field set; kResourceLimit for a value longer than its limit; kInvalidArgument for an unknown
///         key or a bad value (then @p config is left untouched).
[[nodiscard]] takt::Status apply_gui_setting(std::string_view key, std::string_view value, GuiConfig& config) noexcept;

/// Reads the file @p path (takt::read_text_file() into kMaxGuiConfigBytes + 1 bytes) and parses it with the
/// file's directory as base_directory: the part of @p path before its last '/' or '\' (empty when there is none).
/// @return kOk; kResourceLimit for a larger file (error_line 0); the file errors of read_text_file() (kNotFound, …,
///         error_line 0); parse_gui_config()'s errors.
[[nodiscard]] takt::Status load_gui_config(const char* path, GuiConfig& config, std::size_t& error_line) noexcept;

/// The text of a commands file (kSavedCommandsFile): a comment line, then `local.saved-command = <command>` for each
/// of @p local and `ssh.saved-command = <command>` for each of @p ssh, one a line, so that load_gui_config() reads
/// them back (into GuiConfig::local_saved and ssh_saved).
/// @return kOk and @p text; kInvalidArgument for a command that is empty, has a line break or '\0', or spaces at
///         either end (they would be trimmed away); kResourceLimit for a longer command (kMaxCommandBytes) or more
///         than kMaxSavedCommands in a list.
[[nodiscard]] takt::Status format_saved_commands(const std::vector<std::string>& local,
                                                 const std::vector<std::string>& ssh, std::string& text) noexcept;

/// Writes format_saved_commands() of @p local and @p ssh to @p path (replaced), creating its folder when missing.
/// @return kOk; format_saved_commands()'s errors; takt::write_file()'s.
[[nodiscard]] takt::Status save_saved_commands(const char* path, const std::vector<std::string>& local,
                                               const std::vector<std::string>& ssh) noexcept;

/// Longest name of a profile ("Run a command"'s fields saved together), in bytes.
inline constexpr std::size_t kMaxProfileNameBytes{64U};

/// Whether @p name can name a profile (and its file, "<name>.conf"): 1 … kMaxProfileNameBytes bytes of ASCII letters,
/// digits, ' ', '_', '-' and '.', not starting with '.' or ' ' and not ending with '.' or ' ' (so that it is a file
/// name on every system, and no folder or hidden file).
[[nodiscard]] bool valid_profile_name(std::string_view name) noexcept;

/// The text of a profile: the fields of "Run a command" in @p config, as the settings file writes them, one a line,
/// after a comment line: `local.command`, `ssh.host`, `ssh.port` (when not 0), `ssh.user`, `ssh.command`, the
/// `transfer.*` keys, the `debug.*` keys (`debug.arguments` when has_debug_arguments or not empty, each of
/// debug_commands as a `debug.command` line) — each only when it is not empty, its value trimmed of spaces and tabs
/// at either end. Never a password, nor the settings that are not fields of "Run a command" (banner, autosave, ...).
/// The text is checked by reading it back with parse_gui_config() (no base directory).
/// @return kOk and @p text; parse_gui_config()'s error for a value it would refuse (a line break, too long, a host
///         with a space, a '"' or '%' in debug.symbols, ...); then @p text is left as it was.
[[nodiscard]] takt::Status format_gui_profile(const GuiConfig& config, std::string& text) noexcept;

/// Writes format_gui_profile() of @p config to @p path (replaced), creating its folder when missing.
/// @return kOk; format_gui_profile()'s errors; takt::write_file()'s.
[[nodiscard]] takt::Status save_gui_profile(const char* path, const GuiConfig& config) noexcept;

/// The user's settings file (config_paths.cpp): Windows "%APPDATA%\logwerk\logwerk-gui.conf"; elsewhere
/// "$XDG_CONFIG_HOME/logwerk/logwerk-gui.conf", or "$HOME/.config/logwerk/logwerk-gui.conf". Empty when the variable is
/// not set.
[[nodiscard]] std::string user_gui_config_path() noexcept;

/// Whether only its owner can read the file @p path: POSIX, its mode has no group or other permission bits (as
/// OpenSSH wants for private keys); Windows, every entry of its access list that grants reading is for its owner,
/// this user, SYSTEM or the Administrators (as OpenSSH for Windows checks a key; a file without an access list is
/// anyone's). false when it cannot be read.
[[nodiscard]] bool private_file(const char* path) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_GUI_CONFIG_HPP
