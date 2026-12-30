// Every setting of logwerk-gui in one file (settings_bundle.hpp): the paths it may hold, its text both ways, collecting
// from a settings folder and writing into another.
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "logw/terminal/settings_bundle.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

using logw::BundleFile;
using logw::SettingsBundle;
using logw::SettingsPart;

/// Writes @p text to @p path, making its folder.
bool write_text(const std::string& path, const std::string& text) {
    std::error_code ignored{};
    static_cast<void>(std::filesystem::create_directories(std::filesystem::u8path(path).parent_path(), ignored));
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    return takt::is_ok(takt::write_file(path.c_str(), bytes, 0x1A4U));
}

/// The bytes of @p path, or "<missing>".
std::string read_text(const std::string& path) {
    std::vector<std::uint8_t> buffer(65536U);
    const takt::Result<std::size_t> count{takt::read_file(path.c_str(), buffer)};
    if (!count.has_value()) {
        return "<missing>";
    }
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return std::string{reinterpret_cast<const char*>(buffer.data()), count.value()};
}

const BundleFile* find_file(const SettingsBundle& bundle, const std::string_view path) {
    for (const BundleFile& file : bundle.files) {
        if (file.path == path) {
            return &file;
        }
    }
    return nullptr;
}

SettingsBundle sample_bundle() {
    SettingsBundle bundle{};
    bundle.files.push_back(BundleFile{"commands.conf", SettingsPart::kCommands, "local.saved-command = make all\n"});
    // Spaces in the name, CRLF lines, and lines that look like the bundle's own headers.
    bundle.files.push_back(BundleFile{"profiles/board A.conf", SettingsPart::kProfiles,
                                      "ssh.host = 10.0.0.2\r\nend\r\nfile 3 layout.ini\r\n"});
    bundle.files.push_back(BundleFile{"layout.ini", SettingsPart::kLayout, ""});                    // Empty.
    bundle.files.push_back(BundleFile{"themes/Mine.theme", SettingsPart::kThemes, "name = Mine"});  // No last '\n'.
    return bundle;
}

}  // namespace

TEST_CASE(settings_bundle_takes_only_the_settings_files) {
    SettingsPart part{};
    CHECK(logw::settings_bundle_part("logwerk-gui.conf", part));
    CHECK(part == SettingsPart::kSettingsFile);
    CHECK(logw::settings_bundle_part("layout.ini", part));
    CHECK(part == SettingsPart::kLayout);
    CHECK(logw::settings_bundle_part("logwerk-levels.conf", part));
    CHECK(part == SettingsPart::kLevels);
    CHECK(logw::settings_bundle_part("profiles/board A.conf", part));
    CHECK(part == SettingsPart::kProfiles);
    CHECK(logw::settings_bundle_part("themes/My-theme_2.theme", part));
    CHECK(part == SettingsPart::kThemes);

    CHECK(!logw::settings_bundle_part("", part));
    CHECK(!logw::settings_bundle_part("other.conf", part));
    CHECK(!logw::settings_bundle_part("/etc/passwd", part));
    CHECK(!logw::settings_bundle_part("C:/Windows/win.ini", part));
    CHECK(!logw::settings_bundle_part("../logwerk-gui.conf", part));
    CHECK(!logw::settings_bundle_part("profiles/../../x.conf", part));
    CHECK(!logw::settings_bundle_part("profiles/a/b.conf", part));
    CHECK(!logw::settings_bundle_part("profiles\\a.conf", part));
    CHECK(!logw::settings_bundle_part("profiles/.conf", part));
    CHECK(!logw::settings_bundle_part("profiles/.hidden.conf", part));
    CHECK(!logw::settings_bundle_part("profiles/a.theme", part));
    CHECK(!logw::settings_bundle_part("themes/a.conf", part));
    CHECK(!logw::settings_bundle_part("profiles/a.conf ", part));
    CHECK(!logw::settings_bundle_part("edit/1-app.log", part));
}

TEST_CASE(settings_bundle_text_round_trip_is_byte_for_byte) {
    const SettingsBundle bundle{sample_bundle()};
    std::string text{};
    REQUIRE(logw::format_settings_bundle(bundle, text) == takt::Status::kOk);
    CHECK(text.find("logwerk-settings 1\n") != std::string::npos);
    CHECK(text.find("file 45 profiles/board A.conf\n") != std::string::npos);  // Its CRs counted.
    CHECK(text.substr(text.size() - 4U) == "end\n");

    SettingsBundle read{};
    std::size_t line{99U};
    REQUIRE(logw::parse_settings_bundle(text, read, line) == takt::Status::kOk);
    CHECK(line == 0U);
    REQUIRE(read.files.size() == bundle.files.size());
    for (std::size_t i{0U}; i < bundle.files.size(); ++i) {
        CHECK(read.files.at(i).path == bundle.files.at(i).path);
        CHECK(read.files.at(i).part == bundle.files.at(i).part);
        CHECK(read.files.at(i).bytes == bundle.files.at(i).bytes);
    }
    const std::array<std::size_t, logw::kSettingsPartCount> counts{logw::count_parts(read)};
    CHECK(counts.at(static_cast<std::size_t>(SettingsPart::kProfiles)) == 1U);
    CHECK(counts.at(static_cast<std::size_t>(SettingsPart::kSettingsFile)) == 0U);

    // A BOM, CRLF headers and comments between files (an editor on Windows saved it).
    const std::string edited{
        "\xEF\xBB\xBF# made by hand\r\n\r\nlogwerk-settings 1\r\n# commands\r\nfile 2 commands.conf\r\n"
        "ab\nend\r\n"};
    REQUIRE(logw::parse_settings_bundle(edited, read, line) == takt::Status::kOk);
    REQUIRE(read.files.size() == 1U);
    CHECK(read.files.at(0U).bytes == "ab");
    // An empty bundle.
    REQUIRE(logw::format_settings_bundle(SettingsBundle{}, text) == takt::Status::kOk);
    REQUIRE(logw::parse_settings_bundle(text, read, line) == takt::Status::kOk);
    CHECK(read.files.empty());
}

TEST_CASE(settings_bundle_text_refuses_what_it_cannot_trust) {
    SettingsBundle read{sample_bundle()};
    std::size_t line{0U};
    const auto parse = [&read, &line](const std::string& text) {
        return logw::parse_settings_bundle(text, read, line);
    };
    CHECK(parse("") == takt::Status::kInvalidArgument);
    CHECK(parse("hello\n") == takt::Status::kInvalidArgument);
    CHECK(line == 1U);
    CHECK(parse("logwerk-settings 2\nend\n") == takt::Status::kNotSupported);
    CHECK(parse("logwerk-settings x\nend\n") == takt::Status::kInvalidArgument);
    // Cut short: no end, or a file's bytes missing.
    CHECK(parse("logwerk-settings 1\nfile 2 commands.conf\nab\n") == takt::Status::kInvalidArgument);
    CHECK(line == 4U);
    CHECK(parse("logwerk-settings 1\nfile 9 commands.conf\nab\nend\n") == takt::Status::kInvalidArgument);
    CHECK(line == 2U);
    CHECK(parse("logwerk-settings 1\nfile 1 commands.conf\nab\nend\n") == takt::Status::kInvalidArgument);  // Size.
    // Paths outside the whitelist, a path twice, a bad size.
    CHECK(parse("logwerk-settings 1\nfile 1 ../x.conf\na\nend\n") == takt::Status::kInvalidArgument);
    CHECK(parse("logwerk-settings 1\nfile 1 /etc/profile\na\nend\n") == takt::Status::kInvalidArgument);
    CHECK(parse("logwerk-settings 1\nfile 1 layout.ini\na\nfile 1 layout.ini\nb\nend\n") ==
          takt::Status::kInvalidArgument);
    CHECK(line == 4U);
    CHECK(parse("logwerk-settings 1\nfile -1 layout.ini\na\nend\n") == takt::Status::kInvalidArgument);
    CHECK(parse("logwerk-settings 1\nfile  1 layout.ini\na\nend\n") == takt::Status::kInvalidArgument);
    CHECK(parse("logwerk-settings 1\nfile 1048577 layout.ini\na\nend\n") == takt::Status::kResourceLimit);
    CHECK(parse("logwerk-settings 1\nfile 12345678 layout.ini\na\nend\n") == takt::Status::kInvalidArgument);
    CHECK(parse("logwerk-settings 1\nother 1 layout.ini\na\nend\n") == takt::Status::kInvalidArgument);
    CHECK(parse(std::string(logw::kMaxBundleBytes + 1U, '#')) == takt::Status::kResourceLimit);
    CHECK(line == 0U);
    // On error the bundle is left as it was.
    CHECK(read.files.size() == sample_bundle().files.size());

    // Writing refuses the same paths.
    std::string text{"unchanged"};
    SettingsBundle bad{};
    bad.files.push_back(BundleFile{"../evil.conf", SettingsPart::kSettingsFile, "x"});
    CHECK(logw::format_settings_bundle(bad, text) == takt::Status::kInvalidArgument);
    bad.files.at(0U).path = "layout.ini";
    bad.files.push_back(BundleFile{"layout.ini", SettingsPart::kLayout, "y"});
    CHECK(logw::format_settings_bundle(bad, text) == takt::Status::kInvalidArgument);
    CHECK(text == "unchanged");
}

TEST_CASE(settings_are_collected_from_a_folder_and_written_into_another) {
    const test::TempDirectory from{};
    const test::TempDirectory to{};
    REQUIRE(from.valid());
    REQUIRE(to.valid());
    REQUIRE(write_text(from.entry("logwerk-gui.conf"),
                       "history = 5000\r\n  ssh.password = secret\r\nssh.host = h\nssh.password=x"));
    REQUIRE(write_text(from.entry("commands.conf"), "ssh.saved-command = journalctl -f\n"));
    REQUIRE(write_text(from.entry("layout.ini"), "[Window][All###Logs]\n"));
    REQUIRE(write_text(from.entry("profiles/board B.conf"), "ssh.host = b\n"));
    REQUIRE(write_text(from.entry("profiles/board A.conf"), "ssh.host = a\n"));
    REQUIRE(write_text(from.entry("profiles/notes.txt"), "not a profile\n"));
    REQUIRE(write_text(from.entry("profiles/.hidden.conf"), "ssh.host = c\n"));
    REQUIRE(write_text(from.entry("themes/Night.theme"), "name = Night\n"));
    REQUIRE(write_text(from.entry("edit/1-app.log"), "a copy being edited\n"));

    logw::SettingsParts parts{logw::kAllSettingsParts};
    parts.at(static_cast<std::size_t>(SettingsPart::kLayout)) = false;
    SettingsBundle bundle{};
    REQUIRE(logw::collect_settings(from.path(), parts, bundle) == takt::Status::kOk);
    REQUIRE(bundle.files.size() == 5U);
    CHECK(bundle.files.at(0U).path == "logwerk-gui.conf");
    CHECK(bundle.files.at(0U).bytes == "history = 5000\r\nssh.host = h\n");  // The passwords left out.
    CHECK(bundle.files.at(1U).path == "profiles/board A.conf");              // Sorted.
    CHECK(bundle.files.at(2U).path == "profiles/board B.conf");
    CHECK(bundle.files.at(3U).path == "commands.conf");
    CHECK(bundle.files.at(4U).path == "themes/Night.theme");
    CHECK(find_file(bundle, "layout.ini") == nullptr);
    CHECK(logw::collect_settings("", parts, bundle) == takt::Status::kInvalidArgument);
    CHECK(bundle.files.size() == 5U);

    // Through the text, then into a folder that has a profile of its own and older commands.
    std::string text{};
    REQUIRE(logw::format_settings_bundle(bundle, text) == takt::Status::kOk);
    SettingsBundle read{};
    std::size_t line{0U};
    REQUIRE(logw::parse_settings_bundle(text, read, line) == takt::Status::kOk);
    REQUIRE(write_text(to.entry("profiles/local.conf"), "ssh.host = l\n"));
    REQUIRE(write_text(to.entry("commands.conf"), "old\n"));
    logw::SettingsParts chosen{logw::kAllSettingsParts};
    chosen.at(static_cast<std::size_t>(SettingsPart::kThemes)) = false;
    std::size_t written{0U};
    std::string failed{"x"};
    REQUIRE(logw::write_settings(to.path(), read, chosen, written, failed) == takt::Status::kOk);
    CHECK(written == 4U);
    CHECK(failed.empty());
    CHECK(read_text(to.entry("logwerk-gui.conf")) == "history = 5000\r\nssh.host = h\n");
    CHECK(read_text(to.entry("profiles/board A.conf")) == "ssh.host = a\n");
    CHECK(read_text(to.entry("profiles/board B.conf")) == "ssh.host = b\n");
    CHECK(read_text(to.entry("profiles/local.conf")) == "ssh.host = l\n");                 // Kept.
    CHECK(read_text(to.entry("commands.conf")) == "ssh.saved-command = journalctl -f\n");  // Replaced.
    CHECK(read_text(to.entry("themes/Night.theme")) == "<missing>");                       // Not chosen.

    // A path outside the whitelist: nothing is written.
    SettingsBundle bad{};
    bad.files.push_back(BundleFile{"layout.ini", SettingsPart::kLayout, "a"});
    bad.files.push_back(BundleFile{"../escape.conf", SettingsPart::kSettingsFile, "b"});
    CHECK(logw::write_settings(to.path(), bad, logw::kAllSettingsParts, written, failed) ==
          takt::Status::kInvalidArgument);
    CHECK(written == 0U);
    CHECK(read_text(to.entry("layout.ini")) == "<missing>");
}

TEST_CASE(settings_bundle_check_notes_problems_and_what_runs) {
    SettingsBundle bundle{};
    bundle.files.push_back(BundleFile{"logwerk-gui.conf", SettingsPart::kSettingsFile,
                                      "local.command = make run\nlocal.run = yes\nssh.host = h\nssh.command = top\n"
                                      "ssh.connect = yes\n"});
    bundle.files.push_back(BundleFile{"profiles/bad.conf", SettingsPart::kProfiles, "ssh.host = a\nssh.port = x\n"});
    bundle.files.push_back(BundleFile{"profiles/good.conf", SettingsPart::kProfiles, "ssh.host = a\n"});
    bundle.files.push_back(BundleFile{"editors.conf", SettingsPart::kEditors, "editor=/usr/bin/gedit\n"});
    bundle.files.push_back(BundleFile{"logwerk-format.conf", SettingsPart::kFormat, "format = {level} {message}\n"});
    bundle.files.push_back(BundleFile{"layout.ini", SettingsPart::kLayout, "anything"});
    const std::vector<logw::BundleNote> notes{logw::check_settings_bundle(bundle, "/settings")};
    REQUIRE(notes.size() == 4U);
    CHECK(notes.at(0U).path == "logwerk-gui.conf");
    CHECK(!notes.at(0U).problem);
    CHECK(notes.at(0U).text.find("make run") != std::string::npos);
    CHECK(notes.at(1U).text.find("connects to h") != std::string::npos);
    CHECK(notes.at(2U).path == "profiles/bad.conf");
    CHECK(notes.at(2U).problem);
    CHECK(notes.at(2U).text.find("line 2") == 0U);
    CHECK(notes.at(3U).path == "editors.conf");
    CHECK(notes.at(3U).text.find("/usr/bin/gedit") != std::string::npos);
    CHECK(!notes.at(3U).problem);

    // A format naming a level only the bundle's levels file has.
    SettingsBundle levels{};
    levels.files.push_back(
        BundleFile{"logwerk-format.conf", SettingsPart::kFormat, "format = {level} {message}\nlevel.NOTICE = N\n"});
    REQUIRE(logw::check_settings_bundle(levels, "/settings").size() == 1U);
    levels.files.push_back(
        BundleFile{"logwerk-levels.conf", SettingsPart::kLevels, "level = INFO\nlevel = NOTICE\nlevel = ERROR\n"});
    const std::vector<logw::BundleNote> with_levels{logw::check_settings_bundle(levels, "/settings")};
    CHECK(with_levels.empty());
    for (const logw::BundleNote& note : with_levels) {
        CHECK(note.text.empty());  // Says which, when it fails.
    }
}
