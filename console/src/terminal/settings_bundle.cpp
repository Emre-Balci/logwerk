/// @file settings_bundle.cpp
/// @brief Every setting of logwerk-gui in one file: see settings_bundle.hpp.

#include "logw/terminal/settings_bundle.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "logw/level/level_set.hpp"
#include "logw/log/line_format.hpp"
#include "logw/terminal/editors.hpp"
#include "logw/terminal/gui_config.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"

namespace logw {
namespace {

/// A part kept in one file of the settings folder.
struct SingleFile final {
    SettingsPart part;
    std::string_view path;
};
constexpr std::array<SingleFile, 7U> kSingleFiles{{
    {SettingsPart::kSettingsFile, kGuiConfigFile},
    {SettingsPart::kCommands, kSavedCommandsFile},
    {SettingsPart::kEditors, "editors.conf"},
    {SettingsPart::kLevels, kDefaultLevelsFile},
    {SettingsPart::kFormat, kDefaultFormatFile},
    {SettingsPart::kAppearance, "appearance.conf"},
    {SettingsPart::kLayout, "layout.ini"},
}};

/// A part kept as files of one folder: "<folder>/<name><extension>".
struct FolderFiles final {
    SettingsPart part;
    std::string_view folder;
    std::string_view extension;
};
constexpr std::array<FolderFiles, 2U> kFolderFiles{{
    {SettingsPart::kProfiles, "profiles", ".conf"},
    {SettingsPart::kThemes, "themes", ".theme"},
}};

constexpr std::array<std::string_view, kSettingsPartCount> kPartLabels{{
    "Settings file (logwerk-gui.conf, without ssh.password)",
    "Profiles",
    "Saved commands",
    "Open with editors",
    "Levels",
    "Format",
    "Look (theme, colours, font)",
    "Theme files",
    "Layout (the sections' places)",
}};

constexpr std::string_view kMagic{"logwerk-settings "};
constexpr std::string_view kFileKey{"file "};
constexpr std::string_view kEnd{"end"};
constexpr std::string_view kBom{"\xEF\xBB\xBF"};
/// Most digits of a file's size (kMaxBundleFileBytes has 7).
constexpr std::size_t kMaxSizeDigits{7U};
/// Permissions of a written file (octal 0600): settings are the user's own.
constexpr std::uint32_t kFilePermissions{0x180U};

[[nodiscard]] std::size_t part_index(const SettingsPart part) noexcept {
    return static_cast<std::size_t>(part);
}

[[nodiscard]] bool starts_with(const std::string_view text, const std::string_view prefix) noexcept {
    return (text.size() >= prefix.size()) && (text.compare(0U, prefix.size(), prefix) == 0);
}

[[nodiscard]] bool ends_with(const std::string_view text, const std::string_view suffix) noexcept {
    return (text.size() >= suffix.size()) && (text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0);
}

[[nodiscard]] std::string_view trimmed(std::string_view text) noexcept {
    while (!text.empty() && ((text.front() == ' ') || (text.front() == '\t'))) {
        text.remove_prefix(1U);
    }
    while (!text.empty() && ((text.back() == ' ') || (text.back() == '\t') || (text.back() == '\r'))) {
        text.remove_suffix(1U);
    }
    return text;
}

/// The settings file's text without its `ssh.password` lines (the other bytes as they are).
[[nodiscard]] std::string without_password(const std::string_view text) noexcept {
    std::string kept{};
    std::size_t start{0U};
    // Bounded: each round moves start past one line.
    while (start < text.size()) {
        const std::size_t end{text.find('\n', start)};
        const std::size_t next{(end == std::string_view::npos) ? text.size() : (end + 1U)};
        const std::string_view line{text.substr(start, next - start)};
        const std::size_t equals{line.find('=')};
        const bool password{(equals != std::string_view::npos) && (trimmed(line.substr(0U, equals)) == "ssh.password")};
        if (!password) {
            kept.append(line);
        }
        start = next;
    }
    return kept;
}

/// Reads @p path into @p bytes through @p buffer.
/// @return kOk; kResourceLimit for a file above kMaxBundleFileBytes; read_file()'s errors.
[[nodiscard]] takt::Status read_bytes(const std::string& path, std::vector<std::uint8_t>& buffer,
                                      std::string& bytes) noexcept {
    const takt::Result<std::size_t> count{takt::read_file(path.c_str(), buffer)};
    if (!count.has_value()) {
        return (count.status() == takt::Status::kOutOfRange) ? takt::Status::kResourceLimit : count.status();
    }
    // Deviation (MISRA C++:2023 Rule 8.2.5): the bytes read as chars, which may alias any object.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    bytes.assign(reinterpret_cast<const char*>(buffer.data()), count.value());
    return takt::Status::kOk;
}

/// The valid names of @p folder's files ending in @p extension, sorted ("<folder>/<name><extension>" each).
[[nodiscard]] std::vector<std::string> folder_paths(const std::string& settings, const FolderFiles& files) noexcept {
    std::vector<std::string> paths{};
    const std::filesystem::path folder{std::filesystem::u8path(settings + "/" + std::string{files.folder})};
    std::error_code error{};
    if (!std::filesystem::is_directory(folder, error)) {
        return paths;
    }
    std::filesystem::directory_iterator entry{folder, error};
    // Bounded: at most kMaxBundleFolderEntries entries are looked at.
    for (std::size_t looked{0U};
         !error && (entry != std::filesystem::directory_iterator{}) && (looked < kMaxBundleFolderEntries); ++looked) {
        const std::string name{entry->path().filename().u8string()};
        const std::string path{std::string{files.folder} + "/" + name};
        SettingsPart part{};
        std::error_code type_error{};
        if (entry->is_regular_file(type_error) && settings_bundle_part(path, part) && (part == files.part)) {
            paths.push_back(path);
        }
        entry.increment(error);
    }
    std::sort(paths.begin(), paths.end());
    return paths;
}

/// Checks @p bundle's paths, counts and sizes, as format_settings_bundle() and write_settings() need them.
[[nodiscard]] takt::Status check_files(const SettingsBundle& bundle) noexcept {
    if (bundle.files.size() > kMaxBundleFiles) {
        return takt::Status::kResourceLimit;
    }
    for (std::size_t i{0U}; i < bundle.files.size(); ++i) {
        const BundleFile& file{bundle.files[i]};
        SettingsPart part{};
        if (!settings_bundle_part(file.path, part)) {
            return takt::Status::kInvalidArgument;
        }
        if (file.bytes.size() > kMaxBundleFileBytes) {
            return takt::Status::kResourceLimit;
        }
        // Bounded: kMaxBundleFiles squared at most.
        for (std::size_t j{0U}; j < i; ++j) {
            if (bundle.files[j].path == file.path) {
                return takt::Status::kInvalidArgument;
            }
        }
    }
    return takt::Status::kOk;
}

/// "line N: " when @p line is not 0.
[[nodiscard]] std::string at_line(const std::size_t line) noexcept {
    return (line == 0U) ? std::string{} : ("line " + std::to_string(line) + ": ");
}

[[nodiscard]] std::string status_words(const takt::Status status) noexcept {
    if (status == takt::Status::kInvalidArgument) {
        return "not valid";
    }
    if (status == takt::Status::kResourceLimit) {
        return "above a limit";
    }
    return std::string{takt::to_string(status)};
}

/// The notes of the settings file @p file (local.run, ssh.connect, a password).
void note_settings_file(const BundleFile& file, const GuiConfig& config, std::vector<BundleNote>& notes) noexcept {
    if (config.local_run && !config.local_command.empty()) {
        notes.push_back(BundleNote{file.path,
                                   "runs \"" + config.local_command +
                                       "\" on this machine when logwerk-gui opens "
                                       "(local.run)",
                                   false});
    }
    if (config.ssh_connect) {
        notes.push_back(BundleNote{file.path,
                                   "connects to " + config.ssh_host + " and runs \"" + config.ssh_command +
                                       "\" there when logwerk-gui opens (ssh.connect)",
                                   false});
    }
    if (config.has_password) {
        notes.push_back(BundleNote{file.path, "holds a password as plain text (ssh.password)", false});
    }
}

/// The paths of @p part's files in the settings folder @p folder: its file, or the valid names of its folder.
[[nodiscard]] std::vector<std::string> part_paths(const std::string& folder, const SettingsPart part) noexcept {
    std::vector<std::string> paths{};
    for (const SingleFile& single : kSingleFiles) {
        if (single.part == part) {
            paths.emplace_back(single.path);
        }
    }
    for (const FolderFiles& files : kFolderFiles) {
        if (files.part == part) {
            paths = folder_paths(folder, files);
        }
    }
    return paths;
}

/// Reads @p part's files from @p folder into @p collected (a missing one left out), @p total counting their bytes.
[[nodiscard]] takt::Status collect_part(const std::string& folder, const SettingsPart part,
                                        std::vector<std::uint8_t>& buffer, std::size_t& total,
                                        SettingsBundle& collected) noexcept {
    for (const std::string& path : part_paths(folder, part)) {
        BundleFile file{path, part, std::string{}};
        std::string full{folder};
        full.push_back('/');
        full.append(path);
        const takt::Status status{read_bytes(full, buffer, file.bytes)};
        if (status == takt::Status::kNotFound) {
            continue;
        }
        if (!takt::is_ok(status)) {
            return status;
        }
        if (part == SettingsPart::kSettingsFile) {
            file.bytes = without_password(file.bytes);
        }
        total += file.bytes.size() + file.path.size() + 32U;  // The header line, generously.
        if ((collected.files.size() >= kMaxBundleFiles) || (total > kMaxBundleBytes)) {
            return takt::Status::kResourceLimit;
        }
        collected.files.push_back(std::move(file));
    }
    return takt::Status::kOk;
}

/// The line of @p text at @p position, without its '\n' and a '\r' before it, in @p line.
/// @return where the next line starts.
[[nodiscard]] std::size_t next_line(const std::string_view text, const std::size_t position,
                                    std::string_view& line) noexcept {
    const std::size_t end{text.find('\n', position)};
    const std::size_t next{(end == std::string_view::npos) ? text.size() : (end + 1U)};
    line = text.substr(position, next - position);
    while (!line.empty() && ((line.back() == '\n') || (line.back() == '\r'))) {
        line.remove_suffix(1U);
    }
    return next;
}

/// The `logwerk-settings <version>` line @p header.
[[nodiscard]] takt::Status parse_version(const std::string_view header) noexcept {
    if (!starts_with(header, kMagic)) {
        return takt::Status::kInvalidArgument;
    }
    const std::string_view version{header.substr(kMagic.size())};
    if (version.empty() || (version.size() > 4U) ||
        (version.find_first_not_of("0123456789") != std::string_view::npos)) {
        return takt::Status::kInvalidArgument;
    }
    return (version == std::to_string(kSettingsBundleVersion)) ? takt::Status::kOk : takt::Status::kNotSupported;
}

/// The `file <size> <path>` line @p header, for a bundle that holds @p read so far: @p file's path and part, and
/// @p size.
[[nodiscard]] takt::Status parse_file_header(const std::string_view header, const SettingsBundle& read,
                                             BundleFile& file, std::size_t& size) noexcept {
    if (!starts_with(header, kFileKey)) {
        return takt::Status::kInvalidArgument;
    }
    const std::string_view rest{header.substr(kFileKey.size())};
    const std::size_t space{rest.find(' ')};
    if ((space == 0U) || (space == std::string_view::npos) || (space > kMaxSizeDigits) ||
        (rest.substr(0U, space).find_first_not_of("0123456789") != std::string_view::npos)) {
        return takt::Status::kInvalidArgument;
    }
    size = 0U;
    for (const char digit : rest.substr(0U, space)) {
        size = (size * 10U) + static_cast<std::size_t>(digit - '0');
    }
    file.path.assign(rest.substr(space + 1U));
    if (!settings_bundle_part(file.path, file.part)) {
        return takt::Status::kInvalidArgument;
    }
    if ((size > kMaxBundleFileBytes) || (read.files.size() >= kMaxBundleFiles)) {
        return takt::Status::kResourceLimit;
    }
    const bool twice{std::any_of(read.files.begin(), read.files.end(),
                                 [&file](const BundleFile& other) noexcept { return other.path == file.path; })};
    return twice ? takt::Status::kInvalidArgument : takt::Status::kOk;
}

/// The note of an editors file that names programs.
void note_editors(const BundleFile& file, const EditorList& editors, std::vector<BundleNote>& notes) noexcept {
    if (editors.programs.empty()) {
        return;
    }
    std::string text{"names the programs Open with starts: "};
    for (std::size_t i{0U}; i < editors.programs.size(); ++i) {
        text.append((i == 0U) ? "" : ", ");
        text.append(editors.programs[i]);
    }
    notes.push_back(BundleNote{file.path, text, false});
}

/// Checks @p file with its reader (@p levels for a format), adding its notes to @p notes.
void check_file(const BundleFile& file, const std::string& folder, const LevelSet& levels,
                std::vector<BundleNote>& notes) noexcept {
    std::size_t line{0U};
    takt::Status status{takt::Status::kOk};
    GuiConfig config{};
    EditorList editors{};
    LineFormat format{};
    switch (file.part) {
        case SettingsPart::kSettingsFile:
            status = parse_gui_config(file.bytes, folder, config, line);
            if (takt::is_ok(status)) {
                note_settings_file(file, config, notes);
            }
            break;
        case SettingsPart::kProfiles:
        case SettingsPart::kCommands:
            status = parse_gui_config(file.bytes, std::string_view{}, config, line);
            break;
        case SettingsPart::kEditors:
            status = parse_editors(file.bytes, editors);
            if (takt::is_ok(status)) {
                note_editors(file, editors, notes);
            }
            break;
        case SettingsPart::kFormat:
            status = parse_line_format(file.bytes, format, line, levels);
            break;
        case SettingsPart::kLevels:  // Checked first, by check_settings_bundle().
        case SettingsPart::kAppearance:
        case SettingsPart::kThemes:
        case SettingsPart::kLayout:
        default:
            break;
    }
    if (!takt::is_ok(status)) {
        notes.push_back(BundleNote{file.path, at_line(line) + status_words(status), true});
    }
}

}  // namespace

std::string_view settings_part_label(const SettingsPart part) noexcept {
    const std::size_t index{part_index(part)};
    return (index < kPartLabels.size()) ? kPartLabels.at(index) : std::string_view{};
}

SettingsPart settings_part_at(const std::size_t index) noexcept {
    return (index < kSettingsPartCount) ? static_cast<SettingsPart>(index) : SettingsPart::kSettingsFile;
}

bool settings_bundle_part(const std::string_view path, SettingsPart& part) noexcept {
    for (const SingleFile& single : kSingleFiles) {
        if (path == single.path) {
            part = single.part;
            return true;
        }
    }
    for (const FolderFiles& files : kFolderFiles) {
        const std::size_t prefix{files.folder.size() + 1U};
        if ((path.size() > (prefix + files.extension.size())) && starts_with(path, files.folder) &&
            (path[files.folder.size()] == '/') && ends_with(path, files.extension)) {
            const std::string_view name{path.substr(prefix, path.size() - prefix - files.extension.size())};
            if (valid_profile_name(name)) {
                part = files.part;
                return true;
            }
        }
    }
    return false;
}

std::array<std::size_t, kSettingsPartCount> count_parts(const SettingsBundle& bundle) noexcept {
    std::array<std::size_t, kSettingsPartCount> counts{};
    for (const BundleFile& file : bundle.files) {
        const std::size_t index{part_index(file.part)};
        if (index < counts.size()) {
            ++counts.at(index);
        }
    }
    return counts;
}

takt::Status collect_settings(const std::string& folder, const SettingsParts& parts, SettingsBundle& bundle) noexcept {
    if (folder.empty()) {
        return takt::Status::kInvalidArgument;
    }
    SettingsBundle collected{};
    std::vector<std::uint8_t> buffer(kMaxBundleFileBytes + 1U);
    std::size_t total{0U};
    // Bounded: kSettingsPartCount parts, each at most kMaxBundleFolderEntries files.
    for (std::size_t index{0U}; index < kSettingsPartCount; ++index) {
        if (parts.at(index)) {
            const takt::Status status{collect_part(folder, settings_part_at(index), buffer, total, collected)};
            if (!takt::is_ok(status)) {
                return status;
            }
        }
    }
    bundle = std::move(collected);
    return takt::Status::kOk;
}

takt::Status format_settings_bundle(const SettingsBundle& bundle, std::string& text) noexcept {
    const takt::Status checked{check_files(bundle)};
    if (!takt::is_ok(checked)) {
        return checked;
    }
    std::string made{
        "# logwerk settings, made by logwerk-gui's Export settings. Import them on another machine with its "
        "Import settings... (Run a command, the Profile row).\n"};
    made.append(kMagic);
    made.append(std::to_string(kSettingsBundleVersion));
    made.push_back('\n');
    for (const BundleFile& file : bundle.files) {
        made.append(kFileKey);
        made.append(std::to_string(file.bytes.size()));
        made.push_back(' ');
        made.append(file.path);
        made.push_back('\n');
        made.append(file.bytes);
        made.push_back('\n');
        if (made.size() > kMaxBundleBytes) {
            return takt::Status::kResourceLimit;
        }
    }
    made.append(kEnd);
    made.push_back('\n');
    if (made.size() > kMaxBundleBytes) {
        return takt::Status::kResourceLimit;
    }
    text = std::move(made);
    return takt::Status::kOk;
}

takt::Status parse_settings_bundle(std::string_view text, SettingsBundle& bundle, std::size_t& error_line) noexcept {
    error_line = 0U;
    if (text.size() > kMaxBundleBytes) {
        return takt::Status::kResourceLimit;
    }
    if (starts_with(text, kBom)) {
        text.remove_prefix(kBom.size());
    }
    SettingsBundle read{};
    bool versioned{false};
    bool ended{false};
    std::size_t position{0U};
    std::size_t line{1U};
    // Bounded: each round moves position past at least one byte (a line, or a file and its line break).
    while (!ended && (position < text.size())) {
        std::string_view header{};
        position = next_line(text, position, header);
        error_line = line;
        ++line;
        if (header.empty() || (header.front() == '#')) {
            continue;
        }
        if (!versioned) {
            const takt::Status status{parse_version(header)};
            if (!takt::is_ok(status)) {
                return status;
            }
            versioned = true;
            continue;
        }
        if (header == kEnd) {
            ended = true;
            continue;
        }
        BundleFile file{};
        std::size_t size{0U};
        const takt::Status status{parse_file_header(header, read, file, size)};
        if (!takt::is_ok(status)) {
            return status;
        }
        if (((text.size() - position) <= size) || (text[position + size] != '\n')) {
            return takt::Status::kInvalidArgument;  // Cut short, or its size is wrong.
        }
        file.bytes.assign(text.substr(position, size));
        line += static_cast<std::size_t>(std::count(file.bytes.begin(), file.bytes.end(), '\n')) + 1U;
        position += size + 1U;
        read.files.push_back(std::move(file));
    }
    if (!ended) {
        error_line = line;
        return takt::Status::kInvalidArgument;
    }
    error_line = 0U;
    bundle = std::move(read);
    return takt::Status::kOk;
}

std::vector<BundleNote> check_settings_bundle(const SettingsBundle& bundle, const std::string& folder) noexcept {
    std::vector<BundleNote> notes{};
    LevelSet levels{builtin_levels()};
    for (const BundleFile& file : bundle.files) {
        if (file.part == SettingsPart::kLevels) {
            LevelSet read{};
            std::size_t line{0U};
            const takt::Status status{parse_levels(file.bytes, read, line)};
            if (takt::is_ok(status)) {
                levels = read;
            } else {
                notes.push_back(BundleNote{file.path, at_line(line) + status_words(status), true});
            }
        }
    }
    for (const BundleFile& file : bundle.files) {
        check_file(file, folder, levels, notes);
    }
    return notes;
}

takt::Status write_settings(const std::string& folder, const SettingsBundle& bundle, const SettingsParts& parts,
                            std::size_t& written, std::string& failed) noexcept {
    written = 0U;
    failed.clear();
    if (folder.empty()) {
        return takt::Status::kInvalidArgument;
    }
    const takt::Status checked{check_files(bundle)};
    if (!takt::is_ok(checked)) {
        return checked;
    }
    for (const BundleFile& file : bundle.files) {
        SettingsPart part{};
        if (!settings_bundle_part(file.path, part) || !parts.at(part_index(part))) {
            continue;
        }
        const std::string path{folder + "/" + file.path};
        std::error_code ignored{};
        static_cast<void>(std::filesystem::create_directories(std::filesystem::u8path(path).parent_path(), ignored));
        // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as unsigned char, which may alias any object.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(file.bytes.data()),
                                                   file.bytes.size()};
        const takt::Status status{takt::write_file_atomically(path.c_str(), bytes, kFilePermissions)};
        if (!takt::is_ok(status)) {
            failed = file.path;
            return status;
        }
        ++written;
    }
    return takt::Status::kOk;
}

}  // namespace logw
