/// @file main.cpp
/// @brief logwerk-gui: a GLFW window with an OpenGL 3 context, Dear ImGui over it, and GuiApp drawing each frame.
///
///     logwerk-gui [--run=<command>]... [--format=<file>|none] [banner options] [--history=N]
///         (no source at start: commands are run from the window; each --run starts one on this machine, as a
///         source of its own)
///     logwerk-gui demo [--threads=N] [--rate=N] [--level=<min>] [banner options] [--history=N]
///     logwerk-gui tail <file | -> [--format=<file>|none] [--max-line=N] [banner options] [--history=N]
///     any of them with [--ssh-host=<host>] [--ssh-port=N] [--ssh-user=<user>] [--ssh-password=<password>]
///         [--ssh-command=<command>] [--ssh-connect[=yes|no]]: the fields of "Over SSH", as the settings file's ssh.*
///
/// --collapse=header,run,toolbar collapses those sections to their title at start (settings_window.hpp,
/// sections_collapsed()).
/// --profile=<name> loads that profile (gui_profiles.cpp: every field of "Run a command" saved together) at start.
/// --export=<file.txt|file.csv> saves the lines the logs pane shows when the window closes.
/// --local-saved-command=<command> and --ssh-saved-command=<command>, as often as needed, list commands in the Command
/// fields' lists (saved_commands.hpp), as the settings file's local.saved-command and ssh.saved-command.
/// --autosave=<file> saves every line that arrives, every --autosave-every=N lines (1000), appended to the file or
/// (--autosave-new-file) in a new numbered file each time; --autosave-levels=ERROR,WARN gives those levels a file of
/// their own too, and --autosave-levels-only leaves out the main file (log/autosave.hpp, read_autosave() of
/// command_options.hpp); the settings file's autosave.* keys give them too, and --autosave=none turns them off.
/// "Run a command" in the window runs a command on this machine, or on another one over SSH, and shows its output
/// (command_job.hpp).
///
/// The banner options are logwerk's (--banner=<file>|none, --banner-image=<picture>, --banner-text=...; a
/// picture with a text: --banner-layout=right|below|above). A bad option is
/// shown in the window's header (a window program has no console on Windows).

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <GLFW/glfw3.h>

#include "gui_app.hpp"
#include "icon.hpp"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "logw/level/level.hpp"
#include "logw/log/line_format.hpp"
#include "logw/log/store.hpp"
#include "logw/terminal/command_options.hpp"
#include "logw/terminal/credentials.hpp"
#include "logw/terminal/gui_config.hpp"
#include "logw/terminal/picture.hpp"
#include "logw/view/layout.hpp"
#include "logw/view/theme.hpp"
#include "look.hpp"
#include "screenshot.hpp"
#include "settings_window.hpp"
#include "sources.hpp"
#include "takt/cli/command_line.hpp"
#include "takt/file/file.hpp"
#include "takt/protocol/text.hpp"
#include "title_icon.hpp"

namespace {

constexpr int kWindowWidth{1280};
constexpr int kWindowHeight{800};
constexpr std::size_t kMaxArguments{64U};

constexpr std::array<std::string_view, 51U> kKnownOptions{{"threads",
                                                           "rate",
                                                           "level",
                                                           "levels",
                                                           "history",
                                                           "format",
                                                           "max-line",
                                                           "banner",
                                                           "banner-image",
                                                           "banner-rows",
                                                           "no-color",
                                                           "no-time",
                                                           "fps",
                                                           "screenshot",
                                                           "window-size",
                                                           "frames",
                                                           "run",
                                                           "export",
                                                           "config",
                                                           "banner-text",
                                                           "collapse",
                                                           "profile",
                                                           "banner-font",
                                                           "banner-spacing",
                                                           "banner-ink",
                                                           "help",
                                                           "settings",
                                                           "ssh-host",
                                                           "ssh-port",
                                                           "ssh-user",
                                                           "ssh-password",
                                                           "ssh-command",
                                                           "ssh-connect",
                                                           "autosave",
                                                           "autosave-every",
                                                           "autosave-new-file",
                                                           "autosave-levels",
                                                           "autosave-levels-only",
                                                           "banner-layout",
                                                           "local-saved-command",
                                                           "ssh-saved-command",
                                                           "about",
                                                           "debug-program",
                                                           "debug-arguments",
                                                           "debug-folder",
                                                           "debug-gdbserver",
                                                           "debug-gdb",
                                                           "debug-symbols",
                                                           "debug-sysroot",
                                                           "debug-command",
                                                           "debug-core"}};
/// The prefix of the option whose value is wiped from the command line once read (wipe_password_arguments()).
constexpr std::string_view kPasswordOption{"--ssh-password="};
/// Most frames --frames may ask for before --screenshot (about 10 s at 60 frames a second).
constexpr std::uint32_t kMaxScreenshotFrames{600U};

void on_glfw_error(const int code, const char* const description) noexcept {
    // Deviation (MISRA C++:2023 Rule 30.0.1): stdio for a diagnostic of the window system, as in letterwerk.
    static_cast<void>(std::fprintf(stderr, "GLFW error %d: %s\n", code, (description != nullptr) ? description : ""));
}

/// Everything main() prepares before the window: the app's settings, and what must outlive it.
struct Prepared final {
    logw::gui::AppSettings app{};
    std::unique_ptr<logw::PictureBanner> picture{};
    int window_width{kWindowWidth};
    int window_height{kWindowHeight};
    std::string screenshot{};   ///< --screenshot: save the window after `frames` frames, then close it.
    std::string export_path{};  ///< --export: save the shown lines (.txt or .csv) when the window closes.
    std::uint32_t frames{30U};
};

/// "<width>x<height>" in pixels, each 200 … 8192.
bool parse_window_size(const std::string_view text, int& width, int& height) noexcept {
    const std::size_t separator{text.find('x')};
    if (separator == std::string_view::npos) {
        return false;
    }
    const std::string_view width_text{text.substr(0U, separator)};
    const std::string_view height_text{text.substr(separator + 1U)};
    const takt::Result<std::uint32_t> w{
        takt::parse_unsigned<std::uint32_t>(takt::Span<const char>{width_text.data(), width_text.size()})};
    const takt::Result<std::uint32_t> h{
        takt::parse_unsigned<std::uint32_t>(takt::Span<const char>{height_text.data(), height_text.size()})};
    const bool ok{w.has_value() && h.has_value() && (w.value() >= 200U) && (w.value() <= 8192U) &&
                  (h.value() >= 200U) && (h.value() <= 8192U)};
    if (ok) {
        width = static_cast<int>(w.value());
        height = static_cast<int>(h.value());
    }
    return ok;
}

/// Reads the command line into @p prepared and starts the source. Errors go to prepared.app.error.
/// The settings file: --config=<file>, else kGuiConfigFile in the working directory, else the user's
/// (user_gui_config_path()), when it exists. @return its path, or "" for none.
std::string find_settings(const std::vector<std::string_view>& tokens) noexcept {
    std::string path{};
    for (const std::string_view token : tokens) {
        if ((token.size() > 9U) && (token.substr(0U, 9U) == "--config=")) {
            path = std::string{token.substr(9U)};
        }
    }
    if (path.empty()) {
        const std::array<std::string, 2U> candidates{{std::string{logw::kGuiConfigFile}, logw::user_gui_config_path()}};
        for (const std::string& candidate : candidates) {
            const takt::Result<bool> exists{takt::file_exists(candidate.c_str())};
            if (path.empty() && !candidate.empty() && exists.has_value() && exists.value()) {
                path = candidate;
            }
        }
    }
    return path;
}

/// Whether @p tokens give the option @p name ("--name" or "--name=...").
bool has_option(const std::vector<std::string_view>& tokens, const std::string_view name) noexcept {
    bool found{false};
    for (const std::string_view token : tokens) {
        if ((token.size() >= (name.size() + 2U)) && (token.substr(0U, 2U) == "--") &&
            (token.substr(2U, name.size()) == name) &&
            ((token.size() == (name.size() + 2U)) || (token[name.size() + 2U] == '='))) {
            found = true;
        }
    }
    return found;
}

/// Reads the settings file into @p prepared: the options it gives that the command line does not are added to
/// @p extra (as "--name=value", so that they are read like the command line's); the fields of "Run a command" go
/// to prepared.app. Errors and notices go to the header.
void apply_settings(const std::vector<std::string_view>& tokens, std::vector<std::string>& extra,
                    Prepared& prepared) noexcept {
    const std::string path{find_settings(tokens)};
    if (path.empty()) {
        return;  // No settings file: everything as before.
    }
    logw::GuiConfig config{};
    std::size_t error_line{0U};
    const takt::Status loaded{logw::load_gui_config(path.c_str(), config, error_line)};
    if (!takt::is_ok(loaded)) {
        prepared.app.error = "error: settings file " + path +
                             ((error_line > 0U) ? (", line " + std::to_string(error_line)) : std::string{}) + ": " +
                             std::string{takt::to_string(loaded)} + " (it is not used) ";
        return;
    }
    const auto add = [&tokens, &extra](const std::string_view name, const std::string& value) noexcept {
        if (!value.empty() && !has_option(tokens, name)) {
            extra.push_back("--" + std::string{name} + "=" + value);
        }
    };
    if (!has_option(tokens, "banner") && !has_option(tokens, "banner-image") && !has_option(tokens, "banner-text")) {
        add("banner", config.banner_none ? std::string{"none"} : config.banner);
        add("banner-image", config.banner_image);
        add("banner-text", config.banner_text);
    }
    add("banner-font", config.banner_font);
    add("banner-layout", config.banner_layout);
    add("banner-spacing", config.has_spacing ? std::to_string(config.banner_spacing) : std::string{});
    add("banner-ink", config.banner_ink);
    add("banner-rows", (config.banner_rows > 0U) ? std::to_string(config.banner_rows) : std::string{});
    add("format", config.format_none ? std::string{"none"} : config.format);
    add("levels", config.levels_none ? std::string{"none"} : config.levels);
    add("history", (config.history > 0U) ? std::to_string(config.history) : std::string{});
    // Autosave: a --autosave on the command line (none included) replaces all of the file's autosave settings.
    if (!has_option(tokens, "autosave")) {
        add("autosave", config.autosave);
        add("autosave-every", (config.autosave_every > 0U) ? std::to_string(config.autosave_every) : std::string{});
        add("autosave-levels", config.autosave_levels);
        const auto add_flag = [&tokens, &extra](const std::string_view name, const bool on) noexcept {
            if (on && !has_option(tokens, name)) {
                extra.push_back("--" + std::string{name});
            }
        };
        add_flag("autosave-new-file", config.autosave_new_file);
        add_flag("autosave-levels-only", config.autosave_levels_only);
    }

    prepared.app.local_command = config.local_command;
    if (config.local_run && !config.local_command.empty() && !has_option(tokens, "run")) {
        extra.push_back("--run=" + config.local_command);
    }
    prepared.app.ssh.host = config.ssh_host;
    prepared.app.ssh.port = config.ssh_port;
    prepared.app.ssh.user = config.ssh_user;
    prepared.app.ssh.command = config.ssh_command;
    if (config.has_password && !config.ssh_password.empty()) {
        if (logw::private_file(path.c_str())) {
            prepared.app.ssh.password = config.ssh_password;
        } else {
            prepared.app.notice = "ssh.password in " + path +
                                  " is not used: others can read the file (let only you read it: chmod 600 on "
                                  "Linux, its Security tab on Windows; or use \"Remember password\")";
        }
    }
    logw::wipe(config.ssh_password);
    prepared.app.ssh_connect = config.ssh_connect;  // Checked against the fields after the --ssh-* options.
    prepared.app.local_saved = config.local_saved;
    prepared.app.ssh_saved = config.ssh_saved;
    // "Debug over SSH" (debug.*); gdb and gdbserver keep DebugSettings' defaults when not given.
    logw::DebugSettings& debug{prepared.app.debug};
    debug.program = config.debug_program;
    debug.arguments = config.debug_arguments;
    debug.folder = config.debug_folder;
    if (!config.debug_gdbserver.empty()) {
        debug.gdbserver = config.debug_gdbserver;
    }
    if (!config.debug_gdb.empty()) {
        debug.gdb = config.debug_gdb;
    }
    debug.symbols = config.debug_symbols;
    debug.sysroot = config.debug_sysroot;
    debug.commands = config.debug_commands;
    prepared.app.debug_core = config.debug_core;
    prepared.app.transfer_upload_file = config.transfer_upload_file;
    prepared.app.transfer_upload_folder = config.transfer_upload_folder;
    prepared.app.transfer_download_file = config.transfer_download_file;
    prepared.app.transfer_download_to = config.transfer_download_to;
    prepared.app.transfer_edit_file = config.transfer_edit_file;
}

/// --profile=<name>: the profile of that name (gui_profiles.cpp, "<settings folder>/profiles/<name>.conf") replaces
/// the fields of "Run a command" the settings file gave (the --ssh-* and --debug-* options, read later, still win).
/// A bad name or a profile that cannot be read is reported in the header, and the fields stay.
void apply_profile(const std::vector<std::string_view>& tokens, Prepared& prepared) noexcept {
    constexpr std::string_view kOption{"--profile="};
    std::string name{};
    for (const std::string_view token : tokens) {
        if ((token.size() >= kOption.size()) && (token.substr(0U, kOption.size()) == kOption)) {
            name = std::string{token.substr(kOption.size())};
        }
    }
    if (name.empty()) {
        return;
    }
    const std::string folder{logw::gui::user_settings_directory()};
    if (!logw::valid_profile_name(name) || folder.empty()) {
        prepared.app.error.append("error: --profile: no such profile name (letters, digits, spaces, _ - .) ");
        return;
    }
    const std::string path{folder + "/profiles/" + name + ".conf"};
    logw::GuiConfig profile{};
    std::size_t line{0U};
    const takt::Status status{logw::load_gui_config(path.c_str(), profile, line)};
    if (!takt::is_ok(status)) {
        prepared.app.error.append("error: profile " + path +
                                  ((line > 0U) ? (", line " + std::to_string(line)) : std::string{}) + ": " +
                                  std::string{takt::to_string(status)} + " (it is not used) ");
        return;
    }
    logw::gui::AppSettings& app{prepared.app};
    app.profile = name;
    app.local_command = profile.local_command;
    app.ssh.host = profile.ssh_host;
    app.ssh.port = profile.ssh_port;
    app.ssh.user = profile.ssh_user;
    app.ssh.command = profile.ssh_command;
    logw::wipe(app.ssh.password);  // The settings file's password is for its own server, not the profile's.
    logw::DebugSettings& debug{app.debug};
    debug = logw::DebugSettings{};
    debug.program = profile.debug_program;
    debug.arguments = profile.debug_arguments;
    debug.folder = profile.debug_folder;
    if (!profile.debug_gdbserver.empty()) {
        debug.gdbserver = profile.debug_gdbserver;
    }
    if (!profile.debug_gdb.empty()) {
        debug.gdb = profile.debug_gdb;
    }
    debug.symbols = profile.debug_symbols;
    debug.sysroot = profile.debug_sysroot;
    debug.commands = profile.debug_commands;
    app.debug_core = profile.debug_core;
    app.transfer_upload_file = profile.transfer_upload_file;
    app.transfer_upload_folder = profile.transfer_upload_folder;
    app.transfer_download_file = profile.transfer_download_file;
    app.transfer_download_to = profile.transfer_download_to;
    app.transfer_edit_file = profile.transfer_edit_file;
}

/// The --debug-* options: each one given replaces that field of "Debug over SSH" (and the settings file's debug.*
/// key), checked as the key is (apply_gui_setting()); a bad one is reported and changes nothing. --debug-command may
/// be given several times: its commands then replace the file's.
void apply_debug_options(const takt::CommandArguments& arguments, const std::vector<std::string_view>& tokens,
                         const takt::CommandOutput& out, Prepared& prepared) noexcept {
    logw::DebugSettings& debug{prepared.app.debug};
    logw::GuiConfig config{};
    const auto given = [&arguments, &out, &config](const std::string_view option, const std::string_view key) noexcept {
        const takt::Result<std::string_view> value{arguments.option(option)};
        if (!value.has_value()) {
            return false;
        }
        const takt::Status status{logw::apply_gui_setting(key, value.value(), config)};
        if (!takt::is_ok(status)) {
            out.line("error: --" + std::string{option} + ": " + std::string{takt::to_string(status)} +
                     " (it is not used)");
        }
        return takt::is_ok(status);
    };
    if (given("debug-program", "debug.program")) {
        debug.program = config.debug_program;
    }
    if (given("debug-arguments", "debug.arguments")) {
        debug.arguments = config.debug_arguments;
    }
    if (given("debug-folder", "debug.folder")) {
        debug.folder = config.debug_folder;
    }
    if (given("debug-gdbserver", "debug.gdbserver")) {
        debug.gdbserver = config.debug_gdbserver;
    }
    if (given("debug-gdb", "debug.gdb")) {
        debug.gdb = config.debug_gdb;
    }
    if (given("debug-symbols", "debug.symbols")) {
        debug.symbols = config.debug_symbols;
    }
    if (given("debug-sysroot", "debug.sysroot")) {
        debug.sysroot = config.debug_sysroot;
    }
    if (given("debug-core", "debug.core")) {
        prepared.app.debug_core = config.debug_core;
    }
    constexpr std::string_view kCommand{"--debug-command="};
    logw::GuiConfig commands{};
    bool any{false};
    for (const std::string_view token : tokens) {
        if ((token.size() > kCommand.size()) && (token.substr(0U, kCommand.size()) == kCommand)) {
            const takt::Status status{
                logw::apply_gui_setting("debug.command", token.substr(kCommand.size()), commands)};
            if (!takt::is_ok(status)) {
                out.line("error: --debug-command: " + std::string{takt::to_string(status)} + " (it is not used)");
            }
            any = true;
        }
    }
    if (any) {
        debug.commands = std::move(commands.debug_commands);
    }
}

/// --local-saved-command=<command> and --ssh-saved-command=<command>, each as often as needed: the commands of the
/// Command fields' lists, put before the settings file's (local.saved-command, ssh.saved-command), with the same
/// checks. A bad one is reported and left out.
void read_saved_commands(const std::vector<std::string_view>& tokens, const takt::CommandOutput& out,
                         Prepared& prepared) noexcept {
    constexpr std::array<std::pair<std::string_view, std::string_view>, 2U> kOptions{
        {{"--local-saved-command=", "local.saved-command"}, {"--ssh-saved-command=", "ssh.saved-command"}}};
    logw::GuiConfig given{};
    for (const std::string_view token : tokens) {
        for (const std::pair<std::string_view, std::string_view>& option : kOptions) {
            if ((token.size() > option.first.size()) && (token.substr(0U, option.first.size()) == option.first)) {
                const takt::Status status{
                    logw::apply_gui_setting(option.second, token.substr(option.first.size()), given)};
                if (!takt::is_ok(status)) {
                    out.line("error: " + std::string{option.first.substr(0U, option.first.size() - 1U)} + ": " +
                             std::string{takt::to_string(status)} + " (it is not listed)");
                }
            }
        }
    }
    for (std::string& command : prepared.app.local_saved) {
        given.local_saved.push_back(std::move(command));
    }
    for (std::string& command : prepared.app.ssh_saved) {
        given.ssh_saved.push_back(std::move(command));
    }
    prepared.app.local_saved = std::move(given.local_saved);
    prepared.app.ssh_saved = std::move(given.ssh_saved);
}

/// The --ssh-* options: each one given replaces that field of "Over SSH" (and the settings file's ssh.* key).
/// Checked as the settings file's keys are (apply_gui_setting()); a bad one is reported, by its name only (never
/// its value: it may be the password), and changes nothing. --ssh-connect alone means --ssh-connect=yes.
/// Then: connect at start only with a host, a user and a command.
void apply_ssh_options(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                       Prepared& prepared) noexcept {
    logw::SshSettings& ssh{prepared.app.ssh};
    const auto given = [&arguments, &out](const std::string_view option, const std::string_view key,
                                          logw::GuiConfig& config) noexcept {
        const takt::Result<std::string_view> value{arguments.option(option)};
        const bool flag{(option == "ssh-connect") && arguments.has_flag(option)};
        if (!value.has_value() && !flag) {
            return false;
        }
        const takt::Status status{
            logw::apply_gui_setting(key, value.has_value() ? value.value() : std::string_view{"yes"}, config)};
        if (!takt::is_ok(status)) {
            out.line("error: --" + std::string{option} + ": " + std::string{takt::to_string(status)} +
                     " (it is not used)");
        }
        return takt::is_ok(status);
    };
    logw::GuiConfig config{};
    if (given("ssh-host", "ssh.host", config)) {
        ssh.host = config.ssh_host;
    }
    if (given("ssh-port", "ssh.port", config)) {
        ssh.port = config.ssh_port;
    }
    if (given("ssh-user", "ssh.user", config)) {
        ssh.user = config.ssh_user;
    }
    if (given("ssh-password", "ssh.password", config)) {
        logw::wipe(ssh.password);
        ssh.password = config.ssh_password;
        logw::wipe(config.ssh_password);
    }
    if (given("ssh-command", "ssh.command", config)) {
        ssh.command = config.ssh_command;
    }
    if (given("ssh-connect", "ssh.connect", config)) {
        prepared.app.ssh_connect = config.ssh_connect;
    }
    prepared.app.ssh_connect =
        prepared.app.ssh_connect && !ssh.host.empty() && !ssh.user.empty() && !ssh.command.empty();
}

/// Overwrites the value of each --ssh-password=... in @p argv with zeros once it has been read, so that the
/// process's own copy of the command line no longer holds it (on Linux, /proc/<pid>/cmdline shows the zeros from
/// then on). Before that, and in the copies the system keeps (Windows), it could still be seen.
void wipe_password_arguments(const int argc, char** const argv) noexcept {
    for (int i{1}; (i < argc) && (static_cast<std::size_t>(i) <= kMaxArguments); ++i) {
        char* const argument{argv[i]};
        const std::string_view text{argument};
        if ((text.size() > kPasswordOption.size()) && (text.substr(0U, kPasswordOption.size()) == kPasswordOption)) {
            for (std::size_t j{kPasswordOption.size()}; j < text.size(); ++j) {
                argument[j] = '\0';
            }
        }
    }
}

void prepare(const int argc, char** const argv, Prepared& prepared) noexcept {
    std::vector<std::string_view> tokens{};
    for (int i{1}; (i < argc) && (static_cast<std::size_t>(i) <= kMaxArguments); ++i) {
        tokens.emplace_back(argv[i]);
    }
    // The settings file's options come after the command line's and only where it gives none.
    std::vector<std::string> extra{};
    apply_settings(tokens, extra, prepared);
    apply_profile(tokens, prepared);
    for (const std::string& option : extra) {
        tokens.emplace_back(option);
    }
    const takt::CommandArguments arguments{takt::Span<const std::string_view>{tokens.data(), tokens.size()}};
    std::string& error{prepared.app.error};
    const takt::CommandOutput out{[&error](const std::string_view text) noexcept {
        if (text != std::string_view{"\n"}) {
            error.append(text);
        } else {
            error.push_back(' ');
        }
    }};

    for (const std::string_view token : tokens) {
        if ((token.size() > 2U) && (token.substr(0U, 2U) == "--")) {
            const std::string_view name{token.substr(2U, token.find('=') - 2U)};
            bool known{false};
            for (const std::string_view option : kKnownOptions) {
                known = known || (option == name);
            }
            if (!known && error.empty()) {
                out.line(std::string_view{"error: unknown option"});
            }
        }
    }

    logw::gui::SourceSettings source{};
    const takt::Result<std::string_view> mode{arguments.positional(0U)};
    source.tail = mode.has_value() && (mode.value() == "tail");
    source.none = !mode.has_value();
    if (mode.has_value() && !source.tail && (mode.value() != "demo")) {
        source.none = true;  // Nothing starts on a word it does not know; the error says why.
        if (error.empty()) {
            out.line(std::string_view{"error: logwerk-gui takes demo or tail <file | ->"});
        }
    }
    if (source.tail) {
        const takt::Result<std::string_view> path{arguments.positional(1U)};
        if (path.has_value()) {
            source.path = std::string{path.value()};
        } else if (error.empty()) {
            out.line(std::string_view{"error: tail takes one file, or - for standard input"});
        } else {
            // An error was already reported.
        }
    }

    const takt::Result<std::size_t> history{arguments.unsigned_option<std::size_t>("history", std::size_t{10000U})};
    const takt::Result<std::uint32_t> threads{arguments.unsigned_option<std::uint32_t>("threads", 3U)};
    const takt::Result<std::uint32_t> rate{arguments.unsigned_option<std::uint32_t>("rate", 20U)};
    const takt::Result<std::size_t> max_line{
        arguments.unsigned_option<std::size_t>("max-line", logw::StoreConfig{}.max_message_bytes)};
    if (history.has_value() && (history.value() > 0U) && (history.value() <= logw::kMaxHistoryLines)) {
        prepared.app.store.history_lines = history.value();
    }
    if (threads.has_value() && (threads.value() > 0U) && (threads.value() <= 16U)) {
        source.threads = threads.value();
    }
    if (rate.has_value() && (rate.value() > 0U) && (rate.value() <= 100000U)) {
        source.rate = rate.value();
    }
    if (max_line.has_value() && (max_line.value() >= logw::kMinMessageBytes) && (max_line.value() <= 8192U)) {
        source.max_line = max_line.value();
        prepared.app.store.max_message_bytes = max_line.value();
    }

    const takt::Result<std::string_view> window_size{arguments.option("window-size")};
    if (window_size.has_value() &&
        !parse_window_size(window_size.value(), prepared.window_width, prepared.window_height) && error.empty()) {
        out.line(std::string_view{"error: --window-size must be <width>x<height> in pixels, 200 to 8192"});
    }
    const takt::Result<std::string_view> export_option{arguments.option("export")};
    if (export_option.has_value()) {
        prepared.export_path = std::string{export_option.value()};
    }
    const takt::Result<std::string_view> screenshot{arguments.option("screenshot")};
    if (screenshot.has_value()) {
        prepared.screenshot = std::string{screenshot.value()};
    }
    const takt::Result<std::uint32_t> frames{arguments.unsigned_option<std::uint32_t>("frames", 30U)};
    if (frames.has_value() && (frames.value() > 0U) && (frames.value() <= kMaxScreenshotFrames)) {
        prepared.frames = frames.value();
    }

    apply_ssh_options(arguments, out, prepared);
    read_saved_commands(tokens, out, prepared);
    apply_debug_options(arguments, tokens, out, prepared);

    logw::ViewOptions view{};
    if (takt::is_ok(logw::console::read_banner_options(arguments, out, view, prepared.picture))) {
        prepared.app.banner = std::move(view.banner);
        prepared.app.picture = prepared.picture.get();
    }

    // The levels: --levels (or the settings file's `levels`), else the levels file Settings saves, else
    // logwerk-levels.conf in the working directory.
    logw::LevelSet levels{logw::builtin_levels()};
    const std::string saved_levels{logw::gui::levels_path()};
    const takt::Result<bool> has_saved{takt::file_exists(saved_levels.c_str())};
    if (!arguments.option("levels").has_value() && !saved_levels.empty() && has_saved.has_value() &&
        has_saved.value()) {
        std::size_t line{0U};
        const takt::Status status{logw::load_levels(saved_levels.c_str(), levels, line)};
        if (!takt::is_ok(status)) {
            out.line("error: levels file " + saved_levels +
                     ((line > 0U) ? (", line " + std::to_string(line)) : std::string{}) + ": " +
                     std::string{takt::to_string(status)} + " (the built-in levels are used)");
        }
    } else {
        static_cast<void>(logw::console::read_levels(arguments, out, levels));
    }
    static_cast<void>(logw::console::read_min_level(arguments, out, levels, source.enabled));
    for (std::size_t i{0U}; i < levels.size(); ++i) {
        source.custom_levels += logw::is_builtin(levels.at(i)) ? 0U : 1U;
    }

    // A mistake is reported in the header and autosave is then not started (the window still opens).
    static_cast<void>(logw::console::read_autosave(arguments, out, levels, prepared.app.autosave));

    // The format file serves tail and the commands run from the window alike: --format (or the settings file's
    // `format`), else logwerk-format.conf in the working directory, else the one Settings > Format saved in the
    // settings folder. Its path goes to Settings, which edits it (also when it could not be read, so that it can be
    // corrected).
    logw::LineFormat format{};
    std::string format_file{};
    static_cast<void>(logw::console::read_format(arguments, out, levels, format, &format_file));
    const std::string saved_format{logw::gui::format_path()};
    const takt::Result<bool> has_saved_format{takt::file_exists(saved_format.c_str())};
    if (format_file.empty() && !arguments.option("format").has_value() && !saved_format.empty() &&
        has_saved_format.has_value() && has_saved_format.value()) {
        format_file = saved_format;
        std::size_t line{0U};
        const takt::Status status{logw::load_line_format(saved_format.c_str(), format, line, levels)};
        if (!takt::is_ok(status)) {
            out.line("error: format file " + saved_format +
                     ((line > 0U) ? (", line " + std::to_string(line)) : std::string{}) + ": " +
                     std::string{takt::to_string(status)} + " (Settings > Format shows it)");
        }
    }
    prepared.app.format = format;
    prepared.app.format_file = format_file;
    prepared.app.show_help = arguments.has_flag("help");
    prepared.app.show_about = arguments.has_flag("about");
    // --collapse=run,toolbar: the sections collapsed to their title at start (their arrows open them again).
    const takt::Result<std::string_view> collapse{arguments.option("collapse")};
    if (collapse.has_value()) {
        prepared.app.collapse_given = logw::gui::parse_section_list(collapse.value(), prepared.app.collapse);
        if (!prepared.app.collapse_given) {
            out.line(std::string_view{"error: --collapse takes header, run, toolbar (separated by commas) or none"});
        }
    }
    const takt::Result<std::string_view> settings_page{arguments.option("settings")};
    prepared.app.show_settings = arguments.has_flag("settings") || settings_page.has_value();
    prepared.app.show_levels = settings_page.has_value() && (settings_page.value() == "levels");
    prepared.app.show_format = settings_page.has_value() && (settings_page.value() == "format");
    // --run=<command>, as often as given: each command a source of its own.
    constexpr std::string_view kRun{"--run="};
    for (const std::string_view token : tokens) {
        if ((token.size() > kRun.size()) && (token.substr(0U, kRun.size()) == kRun)) {
            prepared.app.run_commands.emplace_back(token.substr(kRun.size()));
        }
    }
    // The start-up source's name in the window: "demo", the followed file's name, or "standard input".
    if (source.tail) {
        const std::size_t slash{source.path.find_last_of("/\\")};
        if (source.path == "-") {
            prepared.app.source_name = "standard input";
        } else {
            prepared.app.source_name = (slash == std::string::npos) ? source.path : source.path.substr(slash + 1U);
        }
    } else if (!source.none) {
        prepared.app.source_name = "demo";
    } else {
        // No source at start.
    }
    std::string source_error{};
    if (!takt::is_ok(logw::gui::start_source(source, std::move(format), source_error))) {
        error.append(source_error);
    }
    prepared.app.source = logw::gui::started_source();
    wipe_password_arguments(argc, argv);  // Last: the tokens above view argv.
}

/// The look saved by Settings (appearance.conf in the user's settings folder), or the Dark theme. A broken file
/// is reported in the header and the Dark theme used.
logw::Appearance saved_look(std::string& error) noexcept {
    logw::Appearance look{logw::appearance_of(logw::builtin_theme(0U))};
    const std::string path{logw::gui::appearance_path()};
    const takt::Result<bool> exists{takt::file_exists(path.c_str())};
    if (!path.empty() && exists.has_value() && exists.value()) {
        std::size_t line{0U};
        logw::Appearance loaded{look};
        const takt::Status status{logw::load_appearance(path.c_str(), loaded, line)};
        if (takt::is_ok(status)) {
            look = loaded;
        } else {
            error.append("error: " + path + ((line > 0U) ? (", line " + std::to_string(line)) : std::string{}) + ": " +
                         std::string{takt::to_string(status)} + " (the Dark theme is used) ");
        }
    }
    return look;
}

/// The monitor's content scale (e.g. 1.5 at 150 % on Windows), at least 1.
float content_scale(GLFWwindow* const window) noexcept {
    float x_scale{1.0F};
    float y_scale{1.0F};
    glfwGetWindowContentScale(window, &x_scale, &y_scale);
    return (x_scale > 1.0F) ? x_scale : 1.0F;
}

/// Runs the window's loop until it is closed.
void run(GLFWwindow* const window, Prepared& prepared, const float scale) noexcept {
    logw::gui::GuiApp app{std::move(prepared.app)};  // Its texture needs the OpenGL context: made here.
    // The moved-from password keeps its bytes in its small-string buffer: wiped (its whole capacity).
    logw::gui::wipe_password(prepared.app.ssh);  // NOLINT(bugprone-use-after-move): only to overwrite it.
    std::string font_path{};
    std::uint32_t font_size{0U};
    std::uint32_t frame_count{0U};
    // Not bounded by a count: one frame per round until the window is closed (or --screenshot is taken).
    while (glfwWindowShouldClose(window) == GLFW_FALSE) {
        glfwPollEvents();
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) != 0) {
            glfwWaitEventsTimeout(0.1);
        } else {
            if (app.take_font_change(font_path, font_size)) {
                // Settings chose another font or size: the atlas is rebuilt between frames.
                static_cast<void>(logw::gui::load_fonts(font_path, font_size, scale, true));
            }
            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();
            app.frame();
            ImGui::Render();
            int width{0};
            int height{0};
            glfwGetFramebufferSize(window, &width, &height);
            glViewport(0, 0, width, height);
            const ImVec4 background{logw::gui::theme_color(logw::ThemeColor::kBackground)};
            glClearColor(background.x, background.y, background.z, 1.0F);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            ++frame_count;
            if (!prepared.screenshot.empty() && (frame_count >= prepared.frames)) {
                const logw::Size size{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)};
                const takt::Status saved{
                    logw::gui::save_framebuffer(prepared.screenshot.c_str(), size.columns, size.rows)};
                if (!takt::is_ok(saved)) {
                    // Deviation (MISRA C++:2023 Rule 30.0.1): stdio for a diagnostic, as in on_glfw_error().
                    static_cast<void>(std::fprintf(stderr, "cannot save the screenshot: %s\n", takt::to_string(saved)));
                }
                glfwSetWindowShouldClose(window, GLFW_TRUE);
            }
            glfwSwapBuffers(window);
        }
    }
    if (!prepared.export_path.empty()) {
        const takt::Status exported{app.export_shown(prepared.export_path)};
        if (!takt::is_ok(exported)) {
            // Deviation (MISRA C++:2023 Rule 30.0.1): stdio for a diagnostic, as in on_glfw_error().
            static_cast<void>(std::fprintf(stderr, "cannot export: %s\n", takt::to_string(exported)));
        }
    }
    // app (and its texture) is destroyed here, while the OpenGL context still exists.
}

}  // namespace

int main(const int argc, char** const argv) {
    Prepared prepared{};
    prepare(argc, argv, prepared);

    glfwSetErrorCallback(on_glfw_error);
    if (glfwInit() == GLFW_FALSE) {
        logw::gui::stop_source();
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    GLFWwindow* const window{
        glfwCreateWindow(prepared.window_width, prepared.window_height, "logwerk", nullptr, nullptr)};
    if (window == nullptr) {
        glfwTerminate();
        logw::gui::stop_source();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    // The application icon (icon.cpp) for the title bar and the task bar; GLFW picks the size it needs.
    std::array<std::vector<std::uint8_t>, 3U> icon_pixels{
        {logw::gui::icon_rgba(16U), logw::gui::icon_rgba(32U), logw::gui::icon_rgba(48U)}};
    std::array<GLFWimage, 3U> icons{{GLFWimage{16, 16, icon_pixels[0U].data()},
                                     GLFWimage{32, 32, icon_pixels[1U].data()},
                                     GLFWimage{48, 48, icon_pixels[2U].data()}}};
    glfwSetWindowIcon(window, static_cast<int>(icons.size()), icons.data());
    logw::gui::install_title_icon_help(window);

    IMGUI_CHECKVERSION();
    static_cast<void>(ImGui::CreateContext());
    // Every section is a dockable window (gui_app.hpp). Their places are kept in layout.ini in the settings
    // folder, written by Dear ImGui as they change and at exit; --screenshot starts from the default layout and
    // keeps nothing, so that its pictures do not depend on the user's.
    ImGuiIO& io{ImGui::GetIO()};
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    // Outlives the context: DestroyContext() writes the file.
    const std::string layout_file{prepared.screenshot.empty() ? logw::gui::layout_path() : std::string{}};
    if (!layout_file.empty()) {
        std::error_code ignored{};  // No folder: the layout is not kept, nothing else changes.
        static_cast<void>(std::filesystem::create_directories(logw::gui::user_settings_directory(), ignored));
    }
    io.IniFilename = layout_file.empty() ? nullptr : layout_file.c_str();
    logw::gui::add_sections_settings();  // The hidden sections are kept in the same file, read at the first frame.
    ImGui::StyleColorsDark();
    // The look: the one Settings saved, or the Dark theme; its colours, then the font at the monitor's scale.
    const float scale{content_scale(window)};
    prepared.app.look = saved_look(prepared.app.error);
    logw::gui::apply_theme(prepared.app.look.colors);
    logw::gui::apply_style_metrics();
    ImGui::GetStyle().ScaleAllSizes(scale);
    static_cast<void>(logw::gui::load_fonts(prepared.app.look.font, prepared.app.look.font_size, scale, false));
    static_cast<void>(ImGui_ImplGlfw_InitForOpenGL(window, true));
    static_cast<void>(ImGui_ImplOpenGL3_Init("#version 130"));

    run(window, prepared, scale);

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    logw::gui::remove_title_icon_help(window);
    glfwDestroyWindow(window);
    glfwTerminate();
    logw::gui::stop_source();
    return 0;
}
