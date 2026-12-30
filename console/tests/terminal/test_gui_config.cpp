#if !defined(_WIN32)
#include <sys/stat.h>
#endif

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "logw/log/autosave.hpp"
#include "logw/log/store.hpp"
#include "logw/terminal/gdb.hpp"
#include "logw/terminal/gui_config.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/ssh.hpp"
#include "logw/view/banner.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

constexpr std::string_view kHeaderExample{
    "# logwerk-gui.conf\n"
    "# A text in big letters as the built-in \"LOGWERK\" banner (or: banner = a text file or none), and a picture\n"
    "# with it, the text right of, below or above it. banner-font = logwerk (the default), block, big, or a\n"
    "# FIGlet font file.\n"
    "banner-text    = MY SERVICE\n"
    "banner-font    = logwerk\n"
    "banner-spacing = 1\n"
    "banner-image   = logo.png\n"
    "banner-layout  = right\n"
    "banner-rows  = 8\n"
    "format       = my-format.conf\n"
    "history      = 20000\n"
    "# Shown in \"On this machine\"; local.run = yes starts it when the window opens.\n"
    "local.command = make all\n"
    "local.run     = no\n"
    "# The Command fields' lists, one line a command (as many as needed).\n"
    "local.saved-command = make all\n"
    "local.saved-command = ./build/app --verbose\n"
    "# Shown in \"Over SSH\"; ssh.connect = yes connects and runs ssh.command when the window opens.\n"
    "ssh.host     = 192.168.1.10\n"
    "ssh.port     = 22\n"
    "ssh.user     = me\n"
    "# Better: leave the password out and tick \"Remember password\" once.\n"
    "ssh.password = secret\n"
    "ssh.command  = tail -f /var/log/syslog\n"
    "ssh.connect  = no\n"
    "ssh.saved-command = tail -f /var/log/syslog\n"
    "ssh.saved-command = journalctl -f\n"
    "# Saves every line that arrives, every autosave.every lines (log/autosave.hpp); autosave.levels gives those\n"
    "# levels a file of their own too (logs/app.ERROR.txt).\n"
    "autosave            = logs/app.txt\n"
    "autosave.every      = 1000\n"
    "autosave.new-file   = no\n"
    "autosave.levels     = ERROR, WARN\n"
    "autosave.levels-only = no\n"
    "# Shown in \"Debug over SSH\" (gdb.hpp): the program on the server, gdb and the symbols here.\n"
    "debug.program   = /opt/app/bin/app\n"
    "debug.arguments = --config /etc/app.conf\n"
    "debug.folder    = /opt/app\n"
    "debug.gdbserver = gdbserver\n"
    "debug.gdb       = gdb-multiarch\n"
    "debug.symbols   = build/arm/app\n"
    "debug.sysroot   = sysroot/arm\n"
    "debug.command   = set substitute-path /build/app /home/me/app\n"
    "debug.core      = /var/crash/core.app\n"};

takt::Span<const std::uint8_t> bytes_of(const std::string& text) noexcept {
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

bool write_text_file(const std::string& path, const std::string& text) noexcept {
    return takt::is_ok(takt::write_file(path.c_str(), bytes_of(text), 0x1A4U));
}

void check_same(const logw::GuiConfig& actual, const logw::GuiConfig& expected) noexcept {
    CHECK(actual.banner == expected.banner);
    CHECK(actual.banner_none == expected.banner_none);
    CHECK(actual.banner_image == expected.banner_image);
    CHECK(actual.banner_rows == expected.banner_rows);
    CHECK(actual.format == expected.format);
    CHECK(actual.format_none == expected.format_none);
    CHECK(actual.history == expected.history);
    CHECK(actual.local_command == expected.local_command);
    CHECK(actual.local_run == expected.local_run);
    CHECK(actual.ssh_host == expected.ssh_host);
    CHECK(actual.ssh_port == expected.ssh_port);
    CHECK(actual.ssh_user == expected.ssh_user);
    CHECK(actual.ssh_password == expected.ssh_password);
    CHECK(actual.has_password == expected.has_password);
    CHECK(actual.ssh_command == expected.ssh_command);
    CHECK(actual.ssh_connect == expected.ssh_connect);
    CHECK(actual.autosave == expected.autosave);
    CHECK(actual.autosave_every == expected.autosave_every);
    CHECK(actual.autosave_new_file == expected.autosave_new_file);
    CHECK(actual.autosave_levels == expected.autosave_levels);
    CHECK(actual.autosave_levels_only == expected.autosave_levels_only);
    CHECK(actual.local_saved == expected.local_saved);
    CHECK(actual.ssh_saved == expected.ssh_saved);
    CHECK(actual.debug_program == expected.debug_program);
    CHECK(actual.debug_arguments == expected.debug_arguments);
    CHECK(actual.has_debug_arguments == expected.has_debug_arguments);
    CHECK(actual.debug_folder == expected.debug_folder);
    CHECK(actual.debug_gdbserver == expected.debug_gdbserver);
    CHECK(actual.debug_gdb == expected.debug_gdb);
    CHECK(actual.debug_symbols == expected.debug_symbols);
    CHECK(actual.debug_sysroot == expected.debug_sysroot);
    CHECK(actual.debug_commands == expected.debug_commands);
    CHECK(actual.debug_core == expected.debug_core);
}

void parse_ok(const std::string_view text, const std::string_view base_directory, logw::GuiConfig& config) {
    std::size_t line{99U};
    const takt::Status status{logw::parse_gui_config(text, base_directory, config, line)};
    REQUIRE(takt::is_ok(status));
    CHECK(line == 0U);
}

void check_parse_error(const std::string_view text, const takt::Status expected_status, const std::size_t expected_line,
                       const std::string_view base_directory = {}) {
    logw::GuiConfig config{};
    std::size_t line{0U};
    REQUIRE(takt::is_ok(logw::parse_gui_config("banner = keep.txt\n", base_directory, config, line)));
    const logw::GuiConfig saved{config};
    CHECK(logw::parse_gui_config(text, base_directory, config, line) == expected_status);
    CHECK(line == expected_line);
    check_same(config, saved);
}

void check_local_run(const std::string_view value, const bool expected) {
    const std::string text{"local.run = " + std::string{value}};
    logw::GuiConfig config{};
    parse_ok(text, {}, config);
    CHECK(config.local_run == expected);
}

}  // namespace

TEST_CASE(gui_config_defaults) {
    const logw::GuiConfig config{};
    CHECK(config.banner.empty());
    CHECK(!config.banner_none);
    CHECK(!config.local_run);
    CHECK(config.ssh_port == 0U);
    CHECK(config.debug_program.empty());
    CHECK(config.debug_arguments.empty());
    CHECK(!config.has_debug_arguments);
    CHECK(config.debug_folder.empty());
    CHECK(config.debug_gdbserver.empty());
    CHECK(config.debug_gdb.empty());
    CHECK(config.debug_symbols.empty());
    CHECK(config.debug_sysroot.empty());
    CHECK(config.debug_commands.empty());
    CHECK(config.debug_core.empty());
    check_same(config, logw::GuiConfig{});
}

TEST_CASE(gui_config_parse_header_example) {
    constexpr std::string_view kBase{"/home/me/cfg"};
    logw::GuiConfig config{};
    parse_ok(kHeaderExample, kBase, config);
    CHECK(config.banner.empty());
    CHECK(!config.banner_none);
    CHECK(config.banner_text == "MY SERVICE");
    CHECK(config.banner_font == "logwerk");
    CHECK(config.has_spacing);
    CHECK(config.banner_spacing == 1U);
    CHECK(config.banner_image == "/home/me/cfg/logo.png");
    CHECK(config.banner_layout == "right");
    CHECK(config.banner_rows == 8U);
    CHECK(config.format == "/home/me/cfg/my-format.conf");
    CHECK(!config.format_none);
    CHECK(config.history == 20000U);
    CHECK(config.local_command == "make all");
    CHECK(!config.local_run);
    CHECK(config.local_saved == (std::vector<std::string>{"make all", "./build/app --verbose"}));
    CHECK(config.ssh_host == "192.168.1.10");
    CHECK(config.ssh_port == std::uint16_t{22U});
    CHECK(config.ssh_user == "me");
    CHECK(config.ssh_password == "secret");
    CHECK(config.has_password);
    CHECK(config.ssh_command == "tail -f /var/log/syslog");
    CHECK(!config.ssh_connect);
    CHECK(config.ssh_saved == (std::vector<std::string>{"tail -f /var/log/syslog", "journalctl -f"}));
    CHECK(config.autosave == "/home/me/cfg/logs/app.txt");
    CHECK(config.autosave_every == 1000U);
    CHECK(!config.autosave_new_file);
    CHECK(config.autosave_levels == "ERROR, WARN");
    CHECK(!config.autosave_levels_only);
    CHECK(config.debug_program == "/opt/app/bin/app");
    CHECK(config.debug_arguments == "--config /etc/app.conf");
    CHECK(config.has_debug_arguments);
    CHECK(config.debug_folder == "/opt/app");
    CHECK(config.debug_gdbserver == "gdbserver");
    CHECK(config.debug_gdb == "gdb-multiarch");
    CHECK(config.debug_symbols == "/home/me/cfg/build/arm/app");
    CHECK(config.debug_sysroot == "/home/me/cfg/sysroot/arm");
    CHECK(config.debug_commands == (std::vector<std::string>{"set substitute-path /build/app /home/me/app"}));
    CHECK(config.debug_core == "/var/crash/core.app");
}

TEST_CASE(gui_config_parse_empty_and_comment_only_text_keeps_defaults) {
    logw::GuiConfig empty{};
    parse_ok("", {}, empty);
    CHECK(empty.debug_program.empty());
    CHECK(empty.debug_arguments.empty());
    CHECK(!empty.has_debug_arguments);
    CHECK(empty.debug_folder.empty());
    CHECK(empty.debug_gdbserver.empty());
    CHECK(empty.debug_gdb.empty());
    CHECK(empty.debug_symbols.empty());
    CHECK(empty.debug_sysroot.empty());
    CHECK(empty.debug_commands.empty());
    CHECK(empty.debug_core.empty());
    check_same(empty, logw::GuiConfig{});

    logw::GuiConfig comments{};
    parse_ok("# only a comment\n\n", {}, comments);
    check_same(comments, logw::GuiConfig{});
}

TEST_CASE(gui_config_parse_paths_against_the_base_directory) {
    constexpr std::string_view kBase{"/home/me/cfg"};

    logw::GuiConfig relative{};
    parse_ok("banner = logo.txt", kBase, relative);
    CHECK(relative.banner == "/home/me/cfg/logo.txt");

    logw::GuiConfig absolute{};
    parse_ok("banner = /abs/logo.txt", kBase, absolute);
    CHECK(absolute.banner == "/abs/logo.txt");

    logw::GuiConfig drive{};
    parse_ok("banner = C:\\b.txt", kBase, drive);
    CHECK(drive.banner == "C:\\b.txt");

    logw::GuiConfig unc{};
    parse_ok(R"(banner = \\srv\b.txt)", kBase, unc);
    CHECK(unc.banner == R"(\\srv\b.txt)");

    logw::GuiConfig no_banner{};
    parse_ok("banner = none", kBase, no_banner);
    CHECK(no_banner.banner.empty());
    CHECK(no_banner.banner_none);

    logw::GuiConfig no_format{};
    parse_ok("format = none", kBase, no_format);
    CHECK(no_format.format.empty());
    CHECK(no_format.format_none);

    logw::GuiConfig picture{};
    parse_ok("banner-image = pic.png", kBase, picture);
    CHECK(picture.banner_image == "/home/me/cfg/pic.png");

    logw::GuiConfig format{};
    parse_ok("format = f.conf", kBase, format);
    CHECK(format.format == "/home/me/cfg/f.conf");
}

TEST_CASE(gui_config_parse_booleans_in_any_ascii_case) {
    constexpr std::array<std::string_view, 4U> kTrueValues{"YES", "on", "1", "True"};
    constexpr std::array<std::string_view, 4U> kFalseValues{"no", "off", "0", "FALSE"};
    for (const std::string_view value : kTrueValues) {
        check_local_run(value, true);
    }
    for (const std::string_view value : kFalseValues) {
        check_local_run(value, false);
    }
    check_parse_error("local.run = maybe", takt::Status::kInvalidArgument, 1U);

    logw::GuiConfig config{};
    parse_ok("ssh.connect = YES\n", {}, config);
    CHECK(config.ssh_connect);
}

TEST_CASE(gui_config_parse_allows_an_empty_password) {
    logw::GuiConfig config{};
    parse_ok("ssh.password =", {}, config);
    CHECK(config.has_password);
    CHECK(config.ssh_password.empty());
}

TEST_CASE(gui_config_parse_trims_and_keeps_inner_spaces) {
    logw::GuiConfig user{};
    parse_ok("  ssh.user   =   me  ", {}, user);
    CHECK(user.ssh_user == "me");

    logw::GuiConfig tabbed{};
    parse_ok("\t ssh.user \t=\t me \t", {}, tabbed);
    CHECK(tabbed.ssh_user == "me");

    logw::GuiConfig command{};
    parse_ok("local.command = echo a  #  b", {}, command);
    CHECK(command.local_command == "echo a  #  b");
}

TEST_CASE(gui_config_parse_removes_carriage_returns_at_line_ends) {
    logw::GuiConfig config{};
    parse_ok("ssh.host = h\r\nssh.port = 2222\r\n", {}, config);
    CHECK(config.ssh_host == "h");
    CHECK(config.ssh_port == std::uint16_t{2222U});
}

TEST_CASE(gui_config_parse_rejects_unknown_and_malformed_lines) {
    check_parse_error("colour = red", takt::Status::kInvalidArgument, 1U);
    check_parse_error("Banner = x", takt::Status::kInvalidArgument, 1U);
    check_parse_error("banner", takt::Status::kInvalidArgument, 1U);
    check_parse_error("= x", takt::Status::kInvalidArgument, 1U);
    check_parse_error("ssh.host =", takt::Status::kInvalidArgument, 1U);
    check_parse_error("ssh.host = a b", takt::Status::kInvalidArgument, 1U);
    check_parse_error("ssh.user = a b", takt::Status::kInvalidArgument, 1U);
    check_parse_error("local.command =", takt::Status::kInvalidArgument, 1U);
}

TEST_CASE(gui_config_parse_rejects_out_of_range_numbers) {
    check_parse_error("ssh.port = 0", takt::Status::kInvalidArgument, 1U);
    check_parse_error("ssh.port = 65536", takt::Status::kInvalidArgument, 1U);
    check_parse_error("ssh.port = 22a", takt::Status::kInvalidArgument, 1U);
    check_parse_error("ssh.port = -1", takt::Status::kInvalidArgument, 1U);
    check_parse_error("banner-rows = 0", takt::Status::kInvalidArgument, 1U);
    check_parse_error("banner-rows = 65", takt::Status::kInvalidArgument, 1U);
    check_parse_error("history = 0", takt::Status::kInvalidArgument, 1U);
    check_parse_error("history = 1000001", takt::Status::kInvalidArgument, 1U);
}

TEST_CASE(gui_config_parse_rejects_duplicate_and_conflicting_keys) {
    check_parse_error("# c\nssh.host = a\nssh.host = b", takt::Status::kInvalidArgument, 3U);
    check_parse_error("banner = a.txt\nbanner-text = B", takt::Status::kInvalidArgument, 2U);
    check_parse_error("banner-image = a.png\nbanner-image = b.png", takt::Status::kInvalidArgument, 2U);
    check_parse_error("banner-layout = left", takt::Status::kInvalidArgument, 1U);
    check_parse_error("banner-layout = right\nbanner-layout = above", takt::Status::kInvalidArgument, 2U);
}

TEST_CASE(gui_config_parse_enforces_the_size_and_value_limits) {
    check_parse_error(std::string(logw::kMaxGuiConfigBytes + 1U, 'a'), takt::Status::kResourceLimit, 0U);
    check_parse_error("ssh.host = " + std::string(254U, 'a'), takt::Status::kResourceLimit, 1U);
    check_parse_error("ssh.password = " + std::string(257U, 'p'), takt::Status::kResourceLimit, 1U);
    check_parse_error("local.command = " + std::string(logw::kMaxCommandBytes + 1U, 'x'), takt::Status::kResourceLimit,
                      1U);
    check_parse_error("ssh.command = " + std::string(logw::kMaxCommandBytes + 1U, 'x'), takt::Status::kResourceLimit,
                      1U);
    check_parse_error("ssh.user = " + std::string(logw::kMaxUserBytes + 1U, 'u'), takt::Status::kResourceLimit, 1U);
}

TEST_CASE(gui_config_parse_accepts_values_at_the_limits) {
    logw::GuiConfig config{};
    parse_ok(std::string(logw::kMaxGuiConfigBytes, '#'), {}, config);
    check_same(config, logw::GuiConfig{});

    logw::GuiConfig host{};
    const std::string host_text{"ssh.host = " + std::string(logw::kMaxHostBytes, 'a')};
    parse_ok(host_text, {}, host);
    CHECK(host.ssh_host.size() == logw::kMaxHostBytes);

    logw::GuiConfig password{};
    const std::string password_text{"ssh.password = " + std::string(logw::kMaxPasswordBytes, 'p')};
    parse_ok(password_text, {}, password);
    CHECK(password.has_password);
    CHECK(password.ssh_password.size() == logw::kMaxPasswordBytes);

    logw::GuiConfig command{};
    const std::string command_text{"local.command = " + std::string(logw::kMaxCommandBytes, 'x')};
    parse_ok(command_text, {}, command);
    CHECK(command.local_command.size() == logw::kMaxCommandBytes);

    logw::GuiConfig numbers{};
    parse_ok("banner-rows = 64\nhistory = 1000000\nssh.port = 65535\n", {}, numbers);
    CHECK(numbers.banner_rows == 64U);
    CHECK(numbers.history == logw::kMaxHistoryLines);
    CHECK(numbers.ssh_port == std::uint16_t{65535U});
}

TEST_CASE(gui_config_parse_leaves_the_config_untouched_on_error) {
    logw::GuiConfig config{};
    std::size_t line{0U};
    REQUIRE(
        takt::is_ok(logw::parse_gui_config("banner = b.txt\n"
                                           "local.run = yes\n"
                                           "debug.program = /opt/app/bin/app\n"
                                           "debug.arguments = --config /etc/app.conf\n"
                                           "debug.folder = /opt/app\n"
                                           "debug.gdbserver = gdbserver\n"
                                           "debug.gdb = gdb-multiarch\n"
                                           "debug.symbols = build/app\n"
                                           "debug.sysroot = sysroot\n"
                                           "debug.command = info threads\n"
                                           "debug.core = /var/crash/core.app\n",
                                           {}, config, line)));
    const logw::GuiConfig saved{config};
    CHECK(logw::parse_gui_config("ssh.port = x\n", {}, config, line) == takt::Status::kInvalidArgument);
    CHECK(line == 1U);
    check_same(config, saved);
    CHECK(logw::parse_gui_config("debug.program = a\ndebug.program = b\n", {}, config, line) ==
          takt::Status::kInvalidArgument);
    CHECK(line == 2U);
    check_same(config, saved);
}

TEST_CASE(gui_config_load_uses_the_files_directory_as_base) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string subdirectory{directory.entry("dir")};
    REQUIRE(takt::is_ok(takt::create_directory(subdirectory.c_str(), 0x1EDU)));
    const std::string path{subdirectory + "/logwerk-gui.conf"};
    REQUIRE(write_text_file(path, "banner = b.txt\nssh.host = h\n"));

    logw::GuiConfig config{};
    std::size_t line{99U};
    CHECK(takt::is_ok(logw::load_gui_config(path.c_str(), config, line)));
    CHECK(line == 0U);
    CHECK(config.banner == (subdirectory + "/b.txt"));
    CHECK(config.ssh_host == "h");
}

TEST_CASE(gui_config_load_reports_file_errors) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::GuiConfig config{};
    std::size_t line{99U};

    CHECK(logw::load_gui_config(directory.entry("missing.conf").c_str(), config, line) == takt::Status::kNotFound);
    CHECK(line == 0U);

    const std::string large_path{directory.entry("large.conf")};
    REQUIRE(write_text_file(large_path, std::string(logw::kMaxGuiConfigBytes + 1U, 'a')));
    line = 99U;
    CHECK(logw::load_gui_config(large_path.c_str(), config, line) == takt::Status::kResourceLimit);
    CHECK(line == 0U);
}

TEST_CASE(gui_config_load_reports_parse_errors_with_their_line) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("logwerk-gui.conf")};
    REQUIRE(write_text_file(path, "ssh.host = h\nssh.port = x\n"));

    logw::GuiConfig config{};
    std::size_t line{0U};
    CHECK(logw::load_gui_config(path.c_str(), config, line) == takt::Status::kInvalidArgument);
    CHECK(line == 2U);
}

// ssh.password is used on POSIX only from a file that only its owner can read (as OpenSSH wants for keys).
TEST_CASE(gui_config_private_file) {
    CHECK(!logw::private_file(nullptr));
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("settings.conf")};
    const std::string text{"ssh.password = x\n"};
    REQUIRE(takt::is_ok(takt::write_file(
        path.c_str(), takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()},
        0x180U)));  // 0600
#if defined(_WIN32)
    CHECK(logw::private_file(path.c_str()));  // A temporary folder's access list: this user, SYSTEM, Administrators.
    // Readable by every user of the machine (BUILTIN\Users, S-1-5-32-545): no longer private.
    const std::string grant{"icacls \"" + path + "\" /grant *S-1-5-32-545:R >NUL 2>&1"};
    REQUIRE(std::system(grant.c_str()) == 0);  // NOLINT(cert-env33-c): a fixed command and a test file's path
    CHECK(!logw::private_file(path.c_str()));
    CHECK(!logw::private_file(directory.entry("missing.conf").c_str()));
#else
    CHECK(logw::private_file(path.c_str()));
    REQUIRE(::chmod(path.c_str(), 0644) == 0);
    CHECK(!logw::private_file(path.c_str()));
    CHECK(!logw::private_file(directory.entry("missing.conf").c_str()));
#endif
}

TEST_CASE(gui_config_banner_text_keys) {
    logw::GuiConfig config{};
    std::size_t line{0U};
    REQUIRE(logw::parse_gui_config("banner-text = MY SERVICE\nbanner-font = BLOCK\nbanner-spacing = 0\n"
                                   "banner-ink = *\n",
                                   "/cfg", config, line) == takt::Status::kOk);
    CHECK(config.banner_text == "MY SERVICE");
    CHECK(config.banner_font == "BLOCK");
    CHECK(config.has_spacing);
    CHECK(config.banner_spacing == 0U);
    CHECK(config.banner_ink == "*");
    REQUIRE(logw::parse_gui_config("banner-font = fonts/small.flf", "/cfg", config, line) == takt::Status::kOk);
    CHECK(config.banner_font == "/cfg/fonts/small.flf");
    CHECK(!config.has_spacing);
    // banner-text with banner is an error on the second line; spacing above 8 too.
    CHECK(logw::parse_gui_config("banner = b.txt\nbanner-text = X", "", config, line) ==
          takt::Status::kInvalidArgument);
    CHECK(line == 2U);
    CHECK(logw::parse_gui_config("banner-spacing = 9", "", config, line) == takt::Status::kInvalidArgument);
    CHECK(logw::parse_gui_config("banner-text =", "", config, line) == takt::Status::kInvalidArgument);
    CHECK(logw::parse_gui_config("banner-text = " + std::string(logw::kMaxBannerTextBytes + 1U, 'A'), "", config,
                                 line) == takt::Status::kResourceLimit);
}

// logwerk-gui's --ssh-* options: one key at a time, with the settings file's checks; a bad value changes nothing.
TEST_CASE(gui_config_apply_one_setting) {
    logw::GuiConfig config{};
    CHECK(logw::apply_gui_setting("ssh.host", "192.168.1.10", config) == takt::Status::kOk);
    CHECK(config.ssh_host == "192.168.1.10");
    CHECK(logw::apply_gui_setting("ssh.port", "2222", config) == takt::Status::kOk);
    CHECK(config.ssh_port == 2222U);
    CHECK(logw::apply_gui_setting("ssh.user", "me", config) == takt::Status::kOk);
    CHECK(config.ssh_user == "me");
    CHECK(logw::apply_gui_setting("ssh.password", " p@ss word ", config) == takt::Status::kOk);
    CHECK(config.ssh_password == " p@ss word ");  // As given: not trimmed.
    CHECK(config.has_password);
    CHECK(logw::apply_gui_setting("ssh.command", "tail -f /var/log/syslog", config) == takt::Status::kOk);
    CHECK(config.ssh_command == "tail -f /var/log/syslog");
    CHECK(logw::apply_gui_setting("ssh.connect", "YES", config) == takt::Status::kOk);
    CHECK(config.ssh_connect);
    // The same key again is fine (one key per call), and an empty password is allowed.
    CHECK(logw::apply_gui_setting("ssh.connect", "off", config) == takt::Status::kOk);
    CHECK(!config.ssh_connect);
    CHECK(logw::apply_gui_setting("ssh.password", "", config) == takt::Status::kOk);
    CHECK(config.ssh_password.empty());

    CHECK(logw::apply_gui_setting("ssh.host", "a b", config) == takt::Status::kInvalidArgument);
    CHECK(logw::apply_gui_setting("ssh.host", "", config) == takt::Status::kInvalidArgument);
    CHECK(logw::apply_gui_setting("ssh.port", "0", config) == takt::Status::kInvalidArgument);
    CHECK(logw::apply_gui_setting("ssh.port", "65536", config) == takt::Status::kInvalidArgument);
    CHECK(logw::apply_gui_setting("ssh.connect", "maybe", config) == takt::Status::kInvalidArgument);
    CHECK(logw::apply_gui_setting("ssh.command", "", config) == takt::Status::kInvalidArgument);
    CHECK(logw::apply_gui_setting("ssh.user", std::string(logw::kMaxUserBytes + 1U, 'u'), config) ==
          takt::Status::kResourceLimit);
    CHECK(logw::apply_gui_setting("ssh.password", std::string(logw::kMaxPasswordBytes + 1U, 'p'), config) ==
          takt::Status::kResourceLimit);
    CHECK(logw::apply_gui_setting("ssh.hostname", "x", config) == takt::Status::kInvalidArgument);
    // Nothing above changed what was set.
    CHECK(config.ssh_host == "192.168.1.10");
    CHECK(config.ssh_port == 2222U);
    CHECK(config.ssh_user == "me");
    CHECK(config.ssh_command == "tail -f /var/log/syslog");
    CHECK(!config.ssh_connect);
}

TEST_CASE(gui_config_autosave_keys) {
    logw::GuiConfig config{};
    parse_ok(
        "autosave = logs/app.txt\n"
        "autosave.every = 250\n"
        "autosave.new-file = yes\n"
        "autosave.levels = ERROR, warn\n"
        "autosave.levels-only = on\n",
        "/etc/logwerk", config);
    CHECK(config.autosave == "/etc/logwerk/logs/app.txt");  // A path, as format's.
    CHECK(config.autosave_every == 250U);
    CHECK(config.autosave_new_file);
    CHECK(config.autosave_levels == "ERROR, warn");  // The names are checked where they are used.
    CHECK(config.autosave_levels_only);

    logw::GuiConfig none{};
    parse_ok("autosave = none\nautosave.every = 1000000", {}, none);
    CHECK(none.autosave.empty());
    CHECK(none.autosave_every == logw::kMaxAutoSaveEvery);
    CHECK(!none.autosave_new_file);

    check_parse_error("autosave =", takt::Status::kInvalidArgument, 1U);
    check_parse_error("autosave = a.txt\nautosave = b.txt", takt::Status::kInvalidArgument, 2U);
    check_parse_error("autosave = " + std::string(logw::kMaxAutoSavePathBytes + 1U, 'a'), takt::Status::kResourceLimit,
                      1U);
    check_parse_error("autosave.every = 0", takt::Status::kInvalidArgument, 1U);
    check_parse_error("autosave.every = 1000001", takt::Status::kInvalidArgument, 1U);
    check_parse_error("autosave.new-file = maybe", takt::Status::kInvalidArgument, 1U);
    check_parse_error("autosave.levels =", takt::Status::kInvalidArgument, 1U);
    check_parse_error("autosave.levels = " + std::string(logw::kMaxAutoSaveLevelsBytes + 1U, 'E'),
                      takt::Status::kResourceLimit, 1U);
    check_parse_error("autosave.levels-only = yes\nautosave.levels-only = no", takt::Status::kInvalidArgument, 2U);
}

// A picture and a text together: banner-image goes with banner or banner-text, placed by banner-layout.
TEST_CASE(gui_config_picture_with_a_text) {
    logw::GuiConfig config{};
    parse_ok("banner-text = MY SERVICE\nbanner-image = logo.png\nbanner-layout = Below", "/cfg", config);
    CHECK(config.banner_text == "MY SERVICE");
    CHECK(config.banner_image == "/cfg/logo.png");
    CHECK(config.banner_layout == "Below");  // As given: checked here, read again where it is used.

    logw::GuiConfig file{};
    parse_ok("banner-image = logo.png\nbanner = art.txt\nbanner-layout = above", {}, file);
    CHECK(file.banner == "art.txt");
    CHECK(file.banner_image == "logo.png");
    CHECK(file.banner_layout == "above");

    logw::GuiConfig none{};
    parse_ok("banner = none\nbanner-image = logo.png", {}, none);
    CHECK(none.banner_none);
    CHECK(none.banner_layout.empty());
}

// The Command fields' lists: repeatable keys, in order, without duplicates, and the commands file that keeps them.
TEST_CASE(gui_config_saved_commands) {
    logw::GuiConfig config{};
    parse_ok(
        "local.saved-command = make all\n"
        "ssh.saved-command = tail -f /var/log/syslog\n"
        "local.saved-command = ./build/app --verbose\n"
        "local.saved-command = make all\n"
        "ssh.saved-command = journalctl -f\n",
        {}, config);
    CHECK(config.local_saved == (std::vector<std::string>{"make all", "./build/app --verbose"}));
    CHECK(config.ssh_saved == (std::vector<std::string>{"tail -f /var/log/syslog", "journalctl -f"}));

    check_parse_error("local.saved-command =", takt::Status::kInvalidArgument, 1U);
    check_parse_error("ssh.saved-command = " + std::string(logw::kMaxCommandBytes + 1U, 'x'),
                      takt::Status::kResourceLimit, 1U);
    std::string full{};
    for (std::size_t i{0U}; i <= logw::kMaxSavedCommands; ++i) {
        full.append("ssh.saved-command = command " + std::to_string(i) + "\n");
    }
    check_parse_error(full, takt::Status::kResourceLimit, logw::kMaxSavedCommands + 1U);

    // One at a time, as logwerk-gui's --local-saved-command and --ssh-saved-command give them.
    logw::GuiConfig given{};
    CHECK(logw::apply_gui_setting("local.saved-command", "make", given) == takt::Status::kOk);
    CHECK(logw::apply_gui_setting("local.saved-command", "make test", given) == takt::Status::kOk);
    CHECK(given.local_saved.size() == 2U);
}

TEST_CASE(gui_config_saved_commands_file) {
    const std::vector<std::string> local{"make all", R"(cmd /c "dir C:\\")"};
    const std::vector<std::string> ssh{"tail -f /var/log/syslog # the system's log"};
    std::string text{};
    REQUIRE(logw::format_saved_commands(local, ssh, text) == takt::Status::kOk);
    CHECK(text.find("local.saved-command = make all\n") != std::string::npos);
    logw::GuiConfig read{};
    parse_ok(text, {}, read);
    CHECK(read.local_saved == local);
    CHECK(read.ssh_saved == ssh);

    CHECK(logw::format_saved_commands({""}, {}, text) == takt::Status::kInvalidArgument);
    CHECK(logw::format_saved_commands({" padded"}, {}, text) == takt::Status::kInvalidArgument);
    CHECK(logw::format_saved_commands({}, {"a\nb"}, text) == takt::Status::kInvalidArgument);
    CHECK(logw::format_saved_commands({std::string(logw::kMaxCommandBytes + 1U, 'x')}, {}, text) ==
          takt::Status::kResourceLimit);

    // Written into a folder that does not exist yet, and read back.
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("settings") + "/" + std::string{logw::kSavedCommandsFile}};
    REQUIRE(logw::save_saved_commands(path.c_str(), local, ssh) == takt::Status::kOk);
    logw::GuiConfig loaded{};
    std::size_t line{0U};
    REQUIRE(logw::load_gui_config(path.c_str(), loaded, line) == takt::Status::kOk);
    CHECK(loaded.local_saved == local);
    CHECK(loaded.ssh_saved == ssh);
}

TEST_CASE(gui_config_debug_paths_and_values) {
    constexpr std::string_view kBase{"/home/me/cfg"};

    logw::GuiConfig absolute{};
    parse_ok("debug.symbols = /abs/app", kBase, absolute);
    CHECK(absolute.debug_symbols == "/abs/app");

    logw::GuiConfig drive{};
    parse_ok("debug.symbols = C:\\b\\app", kBase, drive);
    CHECK(drive.debug_symbols == "C:\\b\\app");

    logw::GuiConfig sysroot{};
    parse_ok("debug.sysroot = root", kBase, sysroot);
    CHECK(sysroot.debug_sysroot == "/home/me/cfg/root");

    logw::GuiConfig no_base{};
    parse_ok("debug.symbols = app", {}, no_base);
    CHECK(no_base.debug_symbols == "app");

    logw::GuiConfig server_paths{};
    parse_ok("debug.program = bin/app\ndebug.folder = rel\ndebug.core = core.1", kBase, server_paths);
    CHECK(server_paths.debug_program == "bin/app");
    CHECK(server_paths.debug_folder == "rel");
    CHECK(server_paths.debug_core == "core.1");

    logw::GuiConfig empty_arguments{};
    parse_ok("debug.arguments =", kBase, empty_arguments);
    CHECK(empty_arguments.debug_arguments.empty());
    CHECK(empty_arguments.has_debug_arguments);

    logw::GuiConfig gdb{};
    parse_ok(R"(debug.gdb = "C:\Arm\bin\gdb.exe" -nx)", kBase, gdb);
    // Not a raw string inside CHECK(): MSVC's preprocessor stringizes it into "\A" escapes (C4129).
    const std::string expected_gdb{R"("C:\Arm\bin\gdb.exe" -nx)"};
    CHECK(gdb.debug_gdb == expected_gdb);

    logw::GuiConfig commands{};
    parse_ok("debug.command = a\ndebug.command = b\ndebug.command = a", kBase, commands);
    CHECK(commands.debug_commands == (std::vector<std::string>{"a", "b", "a"}));
}

TEST_CASE(gui_config_debug_key_errors) {
    constexpr std::string_view kBase{"/home/me/cfg"};
    check_parse_error("debug.program =", takt::Status::kInvalidArgument, 1U);
    check_parse_error("debug.gdb =", takt::Status::kInvalidArgument, 1U);
    check_parse_error("debug.command =", takt::Status::kInvalidArgument, 1U);
    check_parse_error("debug.core =", takt::Status::kInvalidArgument, 1U);
    check_parse_error("debug.program = a\ndebug.program = b", takt::Status::kInvalidArgument, 2U);
    check_parse_error("debug.folder = a\ndebug.folder = b", takt::Status::kInvalidArgument, 2U);
    check_parse_error("debug.symbols = my \"app\"", takt::Status::kInvalidArgument, 1U, kBase);
    check_parse_error("debug.sysroot = 100%", takt::Status::kInvalidArgument, 1U, kBase);
    check_parse_error("Debug.gdb = gdb", takt::Status::kInvalidArgument, 1U);
    check_parse_error("debug.gdbserver = a\ndebug.gdbserver = b", takt::Status::kInvalidArgument, 2U);
}

TEST_CASE(gui_config_debug_limits) {
    check_parse_error("debug.program = " + std::string(logw::kMaxDebugPathBytes + 1U, 'a'),
                      takt::Status::kResourceLimit, 1U);
    check_parse_error("debug.arguments = " + std::string(logw::kMaxDebugArgumentsBytes + 1U, 'a'),
                      takt::Status::kResourceLimit, 1U);
    check_parse_error("debug.gdb = " + std::string(logw::kMaxDebugToolBytes + 1U, 'g'), takt::Status::kResourceLimit,
                      1U);
    check_parse_error("debug.command = " + std::string(logw::kMaxGdbCommandBytes + 1U, 'x'),
                      takt::Status::kResourceLimit, 1U);
    check_parse_error("debug.core = " + std::string(logw::kMaxRemotePathBytes + 1U, 'c'), takt::Status::kResourceLimit,
                      1U);

    logw::GuiConfig limits{};
    parse_ok("debug.program = " + std::string(logw::kMaxDebugPathBytes, 'a') + "\n" +
                 "debug.arguments = " + std::string(logw::kMaxDebugArgumentsBytes, 'a') + "\n" +
                 "debug.gdb = " + std::string(logw::kMaxDebugToolBytes, 'g') + "\n" +
                 "debug.command = " + std::string(logw::kMaxGdbCommandBytes, 'x') + "\n" +
                 "debug.core = " + std::string(logw::kMaxRemotePathBytes, 'c'),
             {}, limits);
    CHECK(limits.debug_program.size() == logw::kMaxDebugPathBytes);
    CHECK(limits.debug_arguments.size() == logw::kMaxDebugArgumentsBytes);
    CHECK(limits.debug_gdb.size() == logw::kMaxDebugToolBytes);
    CHECK(limits.debug_commands.size() == 1U);
    CHECK(limits.debug_commands.front().size() == logw::kMaxGdbCommandBytes);
    CHECK(limits.debug_core.size() == logw::kMaxRemotePathBytes);

    std::string too_many{};
    for (std::size_t i{0U}; i <= logw::kMaxGdbCommands; ++i) {
        too_many.append("debug.command = info threads\n");
    }
    check_parse_error(too_many, takt::Status::kResourceLimit, logw::kMaxGdbCommands + 1U);

    std::string full{};
    for (std::size_t i{0U}; i < logw::kMaxGdbCommands; ++i) {
        full.append("debug.command = info threads\n");
    }
    logw::GuiConfig commands{};
    parse_ok(full, {}, commands);
    CHECK(commands.debug_commands.size() == logw::kMaxGdbCommands);
}

TEST_CASE(gui_config_debug_apply_one_setting) {
    logw::GuiConfig config{};
    CHECK(logw::apply_gui_setting("debug.gdb", "gdb-multiarch", config) == takt::Status::kOk);
    CHECK(config.debug_gdb == "gdb-multiarch");
    CHECK(logw::apply_gui_setting("debug.symbols", "app", config) == takt::Status::kOk);
    CHECK(config.debug_symbols == "app");
    CHECK(logw::apply_gui_setting("debug.command", "x", config) == takt::Status::kOk);
    CHECK(logw::apply_gui_setting("debug.command", "x", config) == takt::Status::kOk);
    CHECK(config.debug_commands == (std::vector<std::string>{"x", "x"}));

    const logw::GuiConfig saved{config};
    CHECK(logw::apply_gui_setting("debug.bogus", "x", config) == takt::Status::kInvalidArgument);
    check_same(config, saved);

    CHECK(logw::apply_gui_setting("debug.program", "", config) == takt::Status::kInvalidArgument);
    CHECK(logw::apply_gui_setting("debug.gdb", "", config) == takt::Status::kInvalidArgument);
    CHECK(logw::apply_gui_setting("debug.command", "", config) == takt::Status::kInvalidArgument);
    CHECK(logw::apply_gui_setting("debug.core", "", config) == takt::Status::kInvalidArgument);
    check_same(config, saved);
    CHECK(logw::apply_gui_setting("debug.arguments", "", config) == takt::Status::kOk);
    CHECK(config.debug_arguments.empty());
    CHECK(config.has_debug_arguments);
}

TEST_CASE(gui_config_transfer_keys) {
    logw::GuiConfig config{};
    parse_ok(
        "transfer.upload-file = build/app\n"
        "transfer.upload-folder = /opt/app\n"
        "transfer.download-file = /var/log/app.log\n"
        "transfer.download-to = C:/logs/app.log\n"
        "transfer.edit-file = etc/app.conf\n",
        "/home/me", config);
    CHECK(config.transfer_upload_file == "/home/me/build/app");  // This machine's: made absolute.
    CHECK(config.transfer_upload_folder == "/opt/app");
    CHECK(config.transfer_download_file == "/var/log/app.log");
    CHECK(config.transfer_download_to == "C:/logs/app.log");
    CHECK(config.transfer_edit_file == "etc/app.conf");  // The server's: as given.

    logw::GuiConfig untouched{};
    std::size_t line{0U};
    CHECK(logw::parse_gui_config("transfer.edit-file = a\ntransfer.edit-file = b\n", {}, untouched, line) ==
          takt::Status::kInvalidArgument);
    CHECK(line == 2U);
    CHECK(logw::parse_gui_config("transfer.upload-folder =\n", {}, untouched, line) == takt::Status::kInvalidArgument);
    const std::string long_path{"transfer.download-to = /" + std::string(logw::kMaxLocalPathBytes, 'x')};
    CHECK(logw::parse_gui_config(long_path, {}, untouched, line) == takt::Status::kResourceLimit);
    CHECK(logw::parse_gui_config("transfer.nothing = x\n", {}, untouched, line) == takt::Status::kInvalidArgument);
}

TEST_CASE(gui_config_profile_names) {
    CHECK(logw::valid_profile_name("board-A"));
    CHECK(logw::valid_profile_name("lab 2.v1_x"));
    CHECK(!logw::valid_profile_name(""));
    CHECK(!logw::valid_profile_name(".hidden"));
    CHECK(!logw::valid_profile_name("name."));
    CHECK(!logw::valid_profile_name(" padded"));
    CHECK(!logw::valid_profile_name("padded "));
    CHECK(!logw::valid_profile_name("a/b"));
    CHECK(!logw::valid_profile_name("a\b"));
    CHECK(!logw::valid_profile_name("con:x"));
    CHECK(!logw::valid_profile_name("t\xc3\xbcrk"));
    CHECK(logw::valid_profile_name(std::string(logw::kMaxProfileNameBytes, 'p')));
    CHECK(!logw::valid_profile_name(std::string(logw::kMaxProfileNameBytes + 1U, 'p')));
}

TEST_CASE(gui_config_profile_round_trip) {
    logw::GuiConfig config{};
    config.local_command = "make all";
    config.ssh_host = "10.0.0.5";
    config.ssh_port = 2222U;
    config.ssh_user = "root";
    config.ssh_password = "secret";  // Never written.
    config.has_password = true;
    config.ssh_command = "  tail -f /var/log/syslog  ";  // Trimmed.
    config.transfer_upload_file = "C:/build/app";
    config.transfer_upload_folder = "/opt/app";
    config.transfer_download_file = "/var/log/app.log";
    config.transfer_download_to = "C:/logs/app.log";
    config.transfer_edit_file = "/etc/app.conf";
    config.debug_program = "/opt/app/bin/app";
    config.has_debug_arguments = true;  // Empty, but given.
    config.debug_folder = "/opt/app";
    config.debug_gdbserver = "gdbserver";
    config.debug_gdb = "gdb-multiarch";
    config.debug_symbols = "C:/build/app.debug";
    config.debug_sysroot = "C:/sysroot";
    config.debug_commands = {"set pagination off", "set pagination off"};
    config.debug_core = "/var/crash/core";
    config.banner_text = "NOT SAVED";
    config.history = 5U;
    std::string text{};
    REQUIRE(logw::format_gui_profile(config, text) == takt::Status::kOk);
    CHECK(text.find("secret") == std::string::npos);
    CHECK(text.find("ssh.password") == std::string::npos);
    CHECK(text.find("banner") == std::string::npos);
    CHECK(text.find("history") == std::string::npos);
    CHECK(text.find("debug.arguments = \n") != std::string::npos);

    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("profiles") + "/board-A.conf"};
    REQUIRE(logw::save_gui_profile(path.c_str(), config) == takt::Status::kOk);
    logw::GuiConfig read{};
    std::size_t line{0U};
    REQUIRE(logw::load_gui_config(path.c_str(), read, line) == takt::Status::kOk);
    CHECK(read.local_command == "make all");
    CHECK(read.ssh_host == "10.0.0.5");
    CHECK(read.ssh_port == 2222U);
    CHECK(read.ssh_user == "root");
    CHECK(!read.has_password);
    CHECK(read.ssh_command == "tail -f /var/log/syslog");
    CHECK(read.transfer_upload_file == "C:/build/app");
    CHECK(read.transfer_upload_folder == "/opt/app");
    CHECK(read.transfer_download_file == "/var/log/app.log");
    CHECK(read.transfer_download_to == "C:/logs/app.log");
    CHECK(read.transfer_edit_file == "/etc/app.conf");
    CHECK(read.debug_program == "/opt/app/bin/app");
    CHECK(read.has_debug_arguments);
    CHECK(read.debug_arguments.empty());
    CHECK(read.debug_gdb == "gdb-multiarch");
    CHECK(read.debug_symbols == "C:/build/app.debug");
    CHECK(read.debug_commands.size() == 2U);
    CHECK(read.debug_core == "/var/crash/core");
    CHECK(read.banner_text.empty());

    // Empty fields: only the comment; a value the settings file refuses: nothing written.
    REQUIRE(logw::format_gui_profile(logw::GuiConfig{}, text) == takt::Status::kOk);
    CHECK(text.find('=') == std::string::npos);
    logw::GuiConfig bad{};
    bad.ssh_host = "has space";
    const std::string before{text};
    CHECK(logw::format_gui_profile(bad, text) == takt::Status::kInvalidArgument);
    CHECK(text == before);
    bad = logw::GuiConfig{};
    bad.debug_symbols = "C:/a\"b";
    CHECK(logw::format_gui_profile(bad, text) == takt::Status::kInvalidArgument);
}
