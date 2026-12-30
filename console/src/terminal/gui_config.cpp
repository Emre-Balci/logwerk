#include "logw/terminal/gui_config.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "logw/log/autosave.hpp"
#include "logw/log/store.hpp"
#include "logw/terminal/gdb.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/ssh.hpp"
#include "logw/view/banner.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"
#include "takt/numeric/integer.hpp"
#include "takt/protocol/text.hpp"

namespace logw {
namespace {

constexpr bool is_trim_character(const char character) noexcept {
    return (character == ' ') || (character == '\t');
}

[[nodiscard]] std::string_view trim(const std::string_view text) noexcept {
    std::size_t begin{0U};
    while ((begin < text.size()) && is_trim_character(text[begin])) {
        ++begin;
    }
    std::size_t end{text.size()};
    while ((end > begin) && is_trim_character(text[end - 1U])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

[[nodiscard]] constexpr char ascii_lower(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
}

[[nodiscard]] bool equals_ignore_ascii_case(const std::string_view left, const std::string_view right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index{0U}; index < left.size(); ++index) {
        if (ascii_lower(left[index]) != ascii_lower(right[index])) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool has_space(const std::string_view text) noexcept {
    for (const char character : text) {
        if (takt::is_space(character) || (character == '\0')) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool is_absolute_path(const std::string_view path) noexcept {
    const bool starts_with_separator{!path.empty() && ((path[0U] == '/') || (path[0U] == '\\'))};
    const bool has_drive{path.size() >= 2U && (path[1U] == ':')};
    return starts_with_separator || has_drive;
}

[[nodiscard]] std::string resolve_path(const std::string_view value, const std::string_view base_directory) noexcept {
    if (is_absolute_path(value) || base_directory.empty()) {
        return std::string{value};
    }
    std::string path{base_directory};
    path.push_back('/');
    path.append(value);
    return path;
}

[[nodiscard]] takt::Status parse_boolean(const std::string_view value, bool& result) noexcept {
    if (equals_ignore_ascii_case(value, "yes") || equals_ignore_ascii_case(value, "true") ||
        equals_ignore_ascii_case(value, "on") || (value == "1")) {
        result = true;
        return takt::Status::kOk;
    }
    if (equals_ignore_ascii_case(value, "no") || equals_ignore_ascii_case(value, "false") ||
        equals_ignore_ascii_case(value, "off") || (value == "0")) {
        result = false;
        return takt::Status::kOk;
    }
    return takt::Status::kInvalidArgument;
}

[[nodiscard]] bool parse_bounded(const std::string_view value, const std::uint64_t minimum, const std::uint64_t maximum,
                                 std::uint64_t& number) noexcept {
    const takt::Result<std::uint64_t> parsed{
        takt::parse_unsigned<std::uint64_t>(takt::Span<const char>{value.data(), value.size()})};
    if (!parsed.has_value()) {
        return false;
    }
    const std::uint64_t parsed_value{parsed.value()};
    if ((parsed_value < minimum) || (parsed_value > maximum)) {
        return false;
    }
    number = parsed_value;
    return true;
}

[[nodiscard]] bool only_spaces(const std::string_view text) noexcept {
    for (const char character : text) {
        if (character != ' ') {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool has_line_break_or_nul(const std::string_view text) noexcept {
    for (const char character : text) {
        if ((character == '\0') || (character == '\r') || (character == '\n')) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool has_shell_unsafe_character(const std::string_view text) noexcept {
    for (const char character : text) {
        if ((character == '"') || (character == '%')) {
            return true;
        }
    }
    return false;
}

struct SeenKeys final {
    bool banner{false};
    bool banner_text{false};
    bool banner_font{false};
    bool banner_spacing{false};
    bool banner_ink{false};
    bool banner_layout{false};
    bool banner_image{false};
    bool banner_rows{false};
    bool format{false};
    bool levels{false};
    bool history{false};
    bool local_command{false};
    bool local_run{false};
    bool ssh_host{false};
    bool ssh_port{false};
    bool ssh_user{false};
    bool ssh_password{false};
    bool ssh_command{false};
    bool ssh_connect{false};
    bool autosave{false};
    bool autosave_every{false};
    bool autosave_new_file{false};
    bool autosave_levels{false};
    bool autosave_levels_only{false};
    bool debug_program{false};
    bool debug_arguments{false};
    bool debug_folder{false};
    bool debug_gdbserver{false};
    bool debug_gdb{false};
    bool debug_symbols{false};
    bool debug_sysroot{false};
    bool debug_core{false};
    bool transfer_upload_file{false};
    bool transfer_upload_folder{false};
    bool transfer_download_file{false};
    bool transfer_download_to{false};
    bool transfer_edit_file{false};
};

[[nodiscard]] takt::Status apply_banner(const std::string_view value, const std::string_view base_directory,
                                        GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.banner || seen.banner_text) {
        return takt::Status::kInvalidArgument;
    }
    seen.banner = true;
    if (value == "none") {
        config.banner_none = true;
        return takt::Status::kOk;
    }
    if (value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    config.banner = resolve_path(value, base_directory);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_banner_image(const std::string_view value, const std::string_view base_directory,
                                              GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.banner_image) {
        return takt::Status::kInvalidArgument;
    }
    seen.banner_image = true;
    if (value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    config.banner_image = resolve_path(value, base_directory);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_banner_rows(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.banner_rows) {
        return takt::Status::kInvalidArgument;
    }
    seen.banner_rows = true;
    std::uint64_t number{0U};
    if (!parse_bounded(value, 1U, kMaxPictureRows, number)) {
        return takt::Status::kInvalidArgument;
    }
    config.banner_rows = static_cast<std::uint32_t>(number);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_format(const std::string_view value, const std::string_view base_directory,
                                        GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.format) {
        return takt::Status::kInvalidArgument;
    }
    seen.format = true;
    if (value == "none") {
        config.format_none = true;
        return takt::Status::kOk;
    }
    if (value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    config.format = resolve_path(value, base_directory);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_levels(const std::string_view value, const std::string_view base_directory,
                                        GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.levels) {
        return takt::Status::kInvalidArgument;
    }
    seen.levels = true;
    if (value == "none") {
        config.levels_none = true;
        return takt::Status::kOk;
    }
    if (value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    config.levels = resolve_path(value, base_directory);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_history(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.history) {
        return takt::Status::kInvalidArgument;
    }
    seen.history = true;
    std::uint64_t number{0U};
    if (!parse_bounded(value, 1U, kMaxHistoryLines, number)) {
        return takt::Status::kInvalidArgument;
    }
    config.history = takt::saturating_narrow<std::size_t>(number);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_command(const std::string_view value, std::string& field, bool& seen) noexcept {
    if (seen) {
        return takt::Status::kInvalidArgument;
    }
    seen = true;
    if (value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    if (value.size() > kMaxCommandBytes) {
        return takt::Status::kResourceLimit;
    }
    field = std::string{value};
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_local_command(const std::string_view value, GuiConfig& config,
                                               SeenKeys& seen) noexcept {
    return apply_command(value, config.local_command, seen.local_command);
}

[[nodiscard]] takt::Status apply_local_run(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.local_run) {
        return takt::Status::kInvalidArgument;
    }
    seen.local_run = true;
    return parse_boolean(value, config.local_run);
}

[[nodiscard]] takt::Status apply_ssh_host(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.ssh_host) {
        return takt::Status::kInvalidArgument;
    }
    seen.ssh_host = true;
    if (value.empty() || has_space(value)) {
        return takt::Status::kInvalidArgument;
    }
    if (value.size() > kMaxHostBytes) {
        return takt::Status::kResourceLimit;
    }
    config.ssh_host = std::string{value};
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_ssh_port(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.ssh_port) {
        return takt::Status::kInvalidArgument;
    }
    seen.ssh_port = true;
    std::uint64_t number{0U};
    if (!parse_bounded(value, 1U, 65535U, number)) {
        return takt::Status::kInvalidArgument;
    }
    config.ssh_port = static_cast<std::uint16_t>(number);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_ssh_user(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.ssh_user) {
        return takt::Status::kInvalidArgument;
    }
    seen.ssh_user = true;
    if (value.empty() || has_space(value)) {
        return takt::Status::kInvalidArgument;
    }
    if (value.size() > kMaxUserBytes) {
        return takt::Status::kResourceLimit;
    }
    config.ssh_user = std::string{value};
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_ssh_password(const std::string_view value, GuiConfig& config,
                                              SeenKeys& seen) noexcept {
    if (seen.ssh_password) {
        return takt::Status::kInvalidArgument;
    }
    seen.ssh_password = true;
    if (value.size() > kMaxPasswordBytes) {
        return takt::Status::kResourceLimit;
    }
    config.ssh_password = std::string{value};
    config.has_password = true;
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_ssh_command(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    return apply_command(value, config.ssh_command, seen.ssh_command);
}

[[nodiscard]] takt::Status apply_ssh_connect(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.ssh_connect) {
        return takt::Status::kInvalidArgument;
    }
    seen.ssh_connect = true;
    return parse_boolean(value, config.ssh_connect);
}

/// One command into a list of saved commands: an existing one is not added again.
[[nodiscard]] takt::Status apply_saved_command(const std::string_view value, std::vector<std::string>& list) noexcept {
    if (value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    if (value.size() > kMaxCommandBytes) {
        return takt::Status::kResourceLimit;
    }
    for (const std::string& command : list) {
        if (command == value) {
            return takt::Status::kOk;
        }
    }
    if (list.size() >= kMaxSavedCommands) {
        return takt::Status::kResourceLimit;
    }
    list.emplace_back(value);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_autosave(const std::string_view value, const std::string_view base_directory,
                                          GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.autosave || value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    seen.autosave = true;
    if (value == "none") {
        return takt::Status::kOk;
    }
    std::string path{resolve_path(value, base_directory)};
    if (path.size() > kMaxAutoSavePathBytes) {
        return takt::Status::kResourceLimit;
    }
    config.autosave = std::move(path);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_autosave_every(const std::string_view value, GuiConfig& config,
                                                SeenKeys& seen) noexcept {
    if (seen.autosave_every) {
        return takt::Status::kInvalidArgument;
    }
    seen.autosave_every = true;
    std::uint64_t number{0U};
    if (!parse_bounded(value, 1U, kMaxAutoSaveEvery, number)) {
        return takt::Status::kInvalidArgument;
    }
    config.autosave_every = static_cast<std::uint32_t>(number);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_autosave_levels(const std::string_view value, GuiConfig& config,
                                                 SeenKeys& seen) noexcept {
    if (seen.autosave_levels || value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    seen.autosave_levels = true;
    if (value.size() > kMaxAutoSaveLevelsBytes) {
        return takt::Status::kResourceLimit;
    }
    config.autosave_levels = std::string{value};
    return takt::Status::kOk;
}

/// One `debug.*` text value: a field given once, with DebugSettings' checks (gdb.hpp's check_debug_settings()).
[[nodiscard]] takt::Status apply_debug_text(const std::string_view value, const std::size_t max_bytes,
                                            const bool required, const bool reject_shell_characters, std::string& field,
                                            bool& seen) noexcept {
    if (seen) {
        return takt::Status::kInvalidArgument;
    }
    seen = true;
    if ((required && only_spaces(value)) || has_line_break_or_nul(value) ||
        (reject_shell_characters && has_shell_unsafe_character(value))) {
        return takt::Status::kInvalidArgument;
    }
    if (value.size() > max_bytes) {
        return takt::Status::kResourceLimit;
    }
    field = std::string{value};
    return takt::Status::kOk;
}

/// A `debug.symbols` or `debug.sysroot` path: made absolute like `banner`, then checked as DebugSettings.
[[nodiscard]] takt::Status apply_debug_local_path(const std::string_view value, const std::string_view base_directory,
                                                  std::string& field, bool& seen) noexcept {
    if (seen) {
        return takt::Status::kInvalidArgument;
    }
    seen = true;
    if (only_spaces(value)) {
        return takt::Status::kInvalidArgument;
    }
    std::string path{resolve_path(value, base_directory)};
    if (has_line_break_or_nul(path) || has_shell_unsafe_character(path)) {
        return takt::Status::kInvalidArgument;
    }
    if (path.size() > kMaxDebugPathBytes) {
        return takt::Status::kResourceLimit;
    }
    field = std::move(path);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_debug_program(const std::string_view value, GuiConfig& config,
                                               SeenKeys& seen) noexcept {
    return apply_debug_text(value, kMaxDebugPathBytes, true, false, config.debug_program, seen.debug_program);
}

[[nodiscard]] takt::Status apply_debug_arguments(const std::string_view value, GuiConfig& config,
                                                 SeenKeys& seen) noexcept {
    const takt::Status status{
        apply_debug_text(value, kMaxDebugArgumentsBytes, false, false, config.debug_arguments, seen.debug_arguments)};
    if (takt::is_ok(status)) {
        config.has_debug_arguments = true;
    }
    return status;
}

[[nodiscard]] takt::Status apply_debug_folder(const std::string_view value, GuiConfig& config,
                                              SeenKeys& seen) noexcept {
    return apply_debug_text(value, kMaxDebugPathBytes, true, false, config.debug_folder, seen.debug_folder);
}

[[nodiscard]] takt::Status apply_debug_gdbserver(const std::string_view value, GuiConfig& config,
                                                 SeenKeys& seen) noexcept {
    return apply_debug_text(value, kMaxDebugToolBytes, true, false, config.debug_gdbserver, seen.debug_gdbserver);
}

[[nodiscard]] takt::Status apply_debug_gdb(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    return apply_debug_text(value, kMaxDebugToolBytes, true, false, config.debug_gdb, seen.debug_gdb);
}

[[nodiscard]] takt::Status apply_debug_symbols(const std::string_view value, const std::string_view base_directory,
                                               GuiConfig& config, SeenKeys& seen) noexcept {
    return apply_debug_local_path(value, base_directory, config.debug_symbols, seen.debug_symbols);
}

[[nodiscard]] takt::Status apply_debug_sysroot(const std::string_view value, const std::string_view base_directory,
                                               GuiConfig& config, SeenKeys& seen) noexcept {
    return apply_debug_local_path(value, base_directory, config.debug_sysroot, seen.debug_sysroot);
}

/// One gdb command into the list: a repeated command is kept (gdb runs it twice).
[[nodiscard]] takt::Status apply_debug_command(const std::string_view value, GuiConfig& config) noexcept {
    if (only_spaces(value) || has_line_break_or_nul(value)) {
        return takt::Status::kInvalidArgument;
    }
    if (value.size() > kMaxGdbCommandBytes) {
        return takt::Status::kResourceLimit;
    }
    if (config.debug_commands.size() >= kMaxGdbCommands) {
        return takt::Status::kResourceLimit;
    }
    config.debug_commands.emplace_back(value);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_debug_core(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    return apply_debug_text(value, kMaxRemotePathBytes, true, false, config.debug_core, seen.debug_core);
}

/// A `transfer.*` path on this machine: made absolute like `banner`, at most kMaxLocalPathBytes bytes.
[[nodiscard]] takt::Status apply_local_path(const std::string_view value, const std::string_view base_directory,
                                            std::string& field, bool& seen) noexcept {
    if (seen) {
        return takt::Status::kInvalidArgument;
    }
    seen = true;
    if (only_spaces(value) || has_line_break_or_nul(value)) {
        return takt::Status::kInvalidArgument;
    }
    std::string path{resolve_path(value, base_directory)};
    if (path.size() > kMaxLocalPathBytes) {
        return takt::Status::kResourceLimit;
    }
    field = std::move(path);
    return takt::Status::kOk;
}

/// The `transfer.*` keys (apply_key()): @p handled is false for any other key.
[[nodiscard]] takt::Status apply_transfer(const std::string_view key, const std::string_view value,
                                          const std::string_view base_directory, GuiConfig& config, SeenKeys& seen,
                                          bool& handled) noexcept {
    handled = true;
    if (key == "transfer.upload-file") {
        return apply_local_path(value, base_directory, config.transfer_upload_file, seen.transfer_upload_file);
    }
    if (key == "transfer.upload-folder") {
        return apply_debug_text(value, kMaxRemotePathBytes, true, false, config.transfer_upload_folder,
                                seen.transfer_upload_folder);
    }
    if (key == "transfer.download-file") {
        return apply_debug_text(value, kMaxRemotePathBytes, true, false, config.transfer_download_file,
                                seen.transfer_download_file);
    }
    if (key == "transfer.download-to") {
        return apply_local_path(value, base_directory, config.transfer_download_to, seen.transfer_download_to);
    }
    if (key == "transfer.edit-file") {
        return apply_debug_text(value, kMaxRemotePathBytes, true, false, config.transfer_edit_file,
                                seen.transfer_edit_file);
    }
    handled = false;
    return takt::Status::kInvalidArgument;
}

[[nodiscard]] takt::Status apply_flag(const std::string_view value, bool& field, bool& seen) noexcept {
    if (seen) {
        return takt::Status::kInvalidArgument;
    }
    seen = true;
    return parse_boolean(value, field);
}

[[nodiscard]] bool same_ignoring_case(const std::string_view value, const std::string_view word) noexcept {
    bool same{value.size() == word.size()};
    for (std::size_t i{0U}; same && (i < value.size()); ++i) {
        const char character{value[i]};
        const char lower{((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a')
                                                                    : character};
        same = (lower == word[i]);
    }
    return same;
}

[[nodiscard]] takt::Status apply_banner_text(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.banner_text || seen.banner) {
        return takt::Status::kInvalidArgument;
    }
    seen.banner_text = true;
    if (value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    if (value.size() > kMaxBannerTextBytes) {
        return takt::Status::kResourceLimit;
    }
    config.banner_text = std::string{value};
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_banner_font(const std::string_view value, const std::string_view base_directory,
                                             GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.banner_font || value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    seen.banner_font = true;
    const bool named{same_ignoring_case(value, "logwerk") || same_ignoring_case(value, "block") ||
                     same_ignoring_case(value, "big")};
    config.banner_font = named ? std::string{value} : resolve_path(value, base_directory);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_banner_spacing(const std::string_view value, GuiConfig& config,
                                                SeenKeys& seen) noexcept {
    if (seen.banner_spacing) {
        return takt::Status::kInvalidArgument;
    }
    seen.banner_spacing = true;
    std::uint64_t number{0U};
    if (!parse_bounded(value, 0U, kMaxTextBannerSpacing, number)) {
        return takt::Status::kInvalidArgument;
    }
    config.banner_spacing = static_cast<std::uint32_t>(number);
    config.has_spacing = true;
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_banner_ink(const std::string_view value, GuiConfig& config, SeenKeys& seen) noexcept {
    if (seen.banner_ink || value.empty() || (value.size() > 4U)) {
        return takt::Status::kInvalidArgument;
    }
    seen.banner_ink = true;
    config.banner_ink = std::string{value};  // One character: checked where it is used (valid_banner_ink()).
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_banner_layout(const std::string_view value, GuiConfig& config,
                                               SeenKeys& seen) noexcept {
    BannerLayout layout{BannerLayout::kRight};
    if (seen.banner_layout || !parse_banner_layout(value, layout)) {
        return takt::Status::kInvalidArgument;
    }
    seen.banner_layout = true;
    config.banner_layout = std::string{value};
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status apply_key(const std::string_view key, const std::string_view value,
                                     const std::string_view base_directory, GuiConfig& config,
                                     SeenKeys& seen) noexcept {
    if (key == "banner") {
        return apply_banner(value, base_directory, config, seen);
    }
    if (key == "banner-image") {
        return apply_banner_image(value, base_directory, config, seen);
    }
    if (key == "banner-text") {
        return apply_banner_text(value, config, seen);
    }
    if (key == "banner-font") {
        return apply_banner_font(value, base_directory, config, seen);
    }
    if (key == "banner-spacing") {
        return apply_banner_spacing(value, config, seen);
    }
    if (key == "banner-ink") {
        return apply_banner_ink(value, config, seen);
    }
    if (key == "banner-layout") {
        return apply_banner_layout(value, config, seen);
    }
    if (key == "banner-rows") {
        return apply_banner_rows(value, config, seen);
    }
    if (key == "format") {
        return apply_format(value, base_directory, config, seen);
    }
    if (key == "levels") {
        return apply_levels(value, base_directory, config, seen);
    }
    if (key == "history") {
        return apply_history(value, config, seen);
    }
    if (key == "local.command") {
        return apply_local_command(value, config, seen);
    }
    if (key == "local.run") {
        return apply_local_run(value, config, seen);
    }
    if (key == "ssh.host") {
        return apply_ssh_host(value, config, seen);
    }
    if (key == "ssh.port") {
        return apply_ssh_port(value, config, seen);
    }
    if (key == "ssh.user") {
        return apply_ssh_user(value, config, seen);
    }
    if (key == "ssh.password") {
        return apply_ssh_password(value, config, seen);
    }
    if (key == "ssh.command") {
        return apply_ssh_command(value, config, seen);
    }
    if (key == "ssh.connect") {
        return apply_ssh_connect(value, config, seen);
    }
    if (key == "local.saved-command") {
        return apply_saved_command(value, config.local_saved);
    }
    if (key == "ssh.saved-command") {
        return apply_saved_command(value, config.ssh_saved);
    }
    if (key == "autosave") {
        return apply_autosave(value, base_directory, config, seen);
    }
    if (key == "autosave.every") {
        return apply_autosave_every(value, config, seen);
    }
    if (key == "autosave.new-file") {
        return apply_flag(value, config.autosave_new_file, seen.autosave_new_file);
    }
    if (key == "autosave.levels") {
        return apply_autosave_levels(value, config, seen);
    }
    if (key == "autosave.levels-only") {
        return apply_flag(value, config.autosave_levels_only, seen.autosave_levels_only);
    }
    if (key == "debug.program") {
        return apply_debug_program(value, config, seen);
    }
    if (key == "debug.arguments") {
        return apply_debug_arguments(value, config, seen);
    }
    if (key == "debug.folder") {
        return apply_debug_folder(value, config, seen);
    }
    if (key == "debug.gdbserver") {
        return apply_debug_gdbserver(value, config, seen);
    }
    if (key == "debug.gdb") {
        return apply_debug_gdb(value, config, seen);
    }
    if (key == "debug.symbols") {
        return apply_debug_symbols(value, base_directory, config, seen);
    }
    if (key == "debug.sysroot") {
        return apply_debug_sysroot(value, base_directory, config, seen);
    }
    if (key == "debug.command") {
        return apply_debug_command(value, config);
    }
    if (key == "debug.core") {
        return apply_debug_core(value, config, seen);
    }
    bool handled{false};
    const takt::Status transfer{apply_transfer(key, value, base_directory, config, seen, handled)};
    if (handled) {
        return transfer;
    }
    return takt::Status::kInvalidArgument;
}

}  // namespace

takt::Status parse_gui_config(const std::string_view text, const std::string_view base_directory, GuiConfig& config,
                              std::size_t& error_line) noexcept {
    error_line = 0U;
    if (text.size() > kMaxGuiConfigBytes) {
        return takt::Status::kResourceLimit;
    }
    GuiConfig parsed{};
    SeenKeys seen{};
    std::size_t position{0U};
    std::size_t line_number{0U};
    while (position < text.size()) {
        ++line_number;
        const std::size_t newline{text.find('\n', position)};
        const bool has_newline{newline != std::string_view::npos};
        std::size_t end{has_newline ? newline : text.size()};
        if (has_newline && (end > position) && (text[end - 1U] == '\r')) {
            --end;
        }
        const std::string_view line{trim(text.substr(position, end - position))};
        if (!line.empty() && (line.front() != '#')) {
            const std::size_t equals{line.find('=')};
            if (equals == std::string_view::npos) {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            const std::string_view key{trim(line.substr(0U, equals))};
            const std::string_view value{trim(line.substr(equals + 1U))};
            if (key.empty()) {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            const takt::Status status{apply_key(key, value, base_directory, parsed, seen)};
            if (!takt::is_ok(status)) {
                error_line = line_number;
                return status;
            }
        }
        if (!has_newline) {
            break;
        }
        position = newline + 1U;
    }
    config = std::move(parsed);
    return takt::Status::kOk;
}

takt::Status apply_gui_setting(const std::string_view key, const std::string_view value, GuiConfig& config) noexcept {
    SeenKeys seen{};
    return apply_key(key, value, std::string_view{}, config, seen);
}

takt::Status format_saved_commands(const std::vector<std::string>& local, const std::vector<std::string>& ssh,
                                   std::string& text) noexcept {
    std::string made{"# The commands saved in logwerk-gui (\"Run a command\", Save), one a line.\n"};
    const std::array<std::pair<std::string_view, const std::vector<std::string>*>, 2U> lists{
        {{"local.saved-command = ", &local}, {"ssh.saved-command = ", &ssh}}};
    for (const std::pair<std::string_view, const std::vector<std::string>*>& list : lists) {
        if (list.second->size() > kMaxSavedCommands) {
            return takt::Status::kResourceLimit;
        }
        for (const std::string& command : *list.second) {
            if (command.size() > kMaxCommandBytes) {
                return takt::Status::kResourceLimit;
            }
            const bool trimmed{!command.empty() && !is_trim_character(command.front()) &&
                               !is_trim_character(command.back())};
            if (!trimmed || (command.find_first_of(std::string_view{"\r\n\0", 3U}) != std::string::npos)) {
                return takt::Status::kInvalidArgument;
            }
            made.append(list.first);
            made.append(command);
            made.push_back('\n');
        }
    }
    text = std::move(made);
    return takt::Status::kOk;
}

takt::Status save_saved_commands(const char* const path, const std::vector<std::string>& local,
                                 const std::vector<std::string>& ssh) noexcept {
    if (path == nullptr) {
        return takt::Status::kInvalidArgument;
    }
    std::string text{};
    const takt::Status status{format_saved_commands(local, ssh, text)};
    if (!takt::is_ok(status)) {
        return status;
    }
    const std::filesystem::path directory{std::filesystem::u8path(path).parent_path()};
    if (!directory.empty()) {
        std::error_code ignored{};
        static_cast<void>(std::filesystem::create_directories(directory, ignored));
    }
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as unsigned char, which may alias any object.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    return takt::write_file(path, bytes, 0x1A4U);
}

bool valid_profile_name(const std::string_view name) noexcept {
    if (name.empty() || (name.size() > kMaxProfileNameBytes) || (name.front() == '.') || (name.front() == ' ') ||
        (name.back() == '.') || (name.back() == ' ')) {
        return false;
    }
    bool valid{true};
    for (const char character : name) {
        const bool letter{((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z'))};
        const bool digit{(character >= '0') && (character <= '9')};
        valid = valid && (letter || digit || (character == ' ') || (character == '_') || (character == '-') ||
                          (character == '.'));
    }
    return valid;
}

takt::Status format_gui_profile(const GuiConfig& config, std::string& text) noexcept {
    std::string made{"# A profile of logwerk-gui's \"Run a command\": its fields, saved together (no password).\n"};
    const auto line = [&made](const std::string_view key, const std::string_view value, const bool always) noexcept {
        const std::string_view trimmed{trim(value)};
        if (always || !trimmed.empty()) {
            made.append(key);
            made.append(" = ");
            made.append(trimmed);
            made.push_back('\n');
        }
    };
    line("local.command", config.local_command, false);
    line("ssh.host", config.ssh_host, false);
    if (config.ssh_port != 0U) {
        line("ssh.port", std::to_string(config.ssh_port), true);
    }
    line("ssh.user", config.ssh_user, false);
    line("ssh.command", config.ssh_command, false);
    line("transfer.upload-file", config.transfer_upload_file, false);
    line("transfer.upload-folder", config.transfer_upload_folder, false);
    line("transfer.download-file", config.transfer_download_file, false);
    line("transfer.download-to", config.transfer_download_to, false);
    line("transfer.edit-file", config.transfer_edit_file, false);
    line("debug.program", config.debug_program, false);
    line("debug.arguments", config.debug_arguments, config.has_debug_arguments);
    line("debug.folder", config.debug_folder, false);
    line("debug.gdbserver", config.debug_gdbserver, false);
    line("debug.gdb", config.debug_gdb, false);
    line("debug.symbols", config.debug_symbols, false);
    line("debug.sysroot", config.debug_sysroot, false);
    // Bounded: at most kMaxGdbCommands are read back; more are refused by the check below.
    for (const std::string& command : config.debug_commands) {
        line("debug.command", command, false);
    }
    line("debug.core", config.debug_core, false);
    // Read back as the file will be: a value the settings file would refuse is not written.
    GuiConfig check{};
    std::size_t error_line{0U};
    const takt::Status status{parse_gui_config(made, std::string_view{}, check, error_line)};
    if (!takt::is_ok(status)) {
        return status;
    }
    text = std::move(made);
    return takt::Status::kOk;
}

takt::Status save_gui_profile(const char* const path, const GuiConfig& config) noexcept {
    if (path == nullptr) {
        return takt::Status::kInvalidArgument;
    }
    std::string text{};
    const takt::Status status{format_gui_profile(config, text)};
    if (!takt::is_ok(status)) {
        return status;
    }
    const std::filesystem::path directory{std::filesystem::u8path(path).parent_path()};
    if (!directory.empty()) {
        std::error_code ignored{};
        static_cast<void>(std::filesystem::create_directories(directory, ignored));
    }
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as unsigned char, which may alias any object.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    return takt::write_file(path, bytes, 0x1A4U);
}

takt::Status load_gui_config(const char* const path, GuiConfig& config, std::size_t& error_line) noexcept {
    error_line = 0U;
    std::array<char, kMaxGuiConfigBytes + 1U> buffer{};
    const takt::Result<std::size_t> count{takt::read_text_file(path, buffer)};
    if (!count.has_value()) {
        return (count.status() == takt::Status::kOutOfRange) ? takt::Status::kResourceLimit : count.status();
    }
    std::string_view base_directory{};
    if (path != nullptr) {
        const std::string_view path_text{path};
        const std::size_t separator{path_text.find_last_of("/\\")};
        if (separator != std::string_view::npos) {
            base_directory = path_text.substr(0U, separator);
        }
    }
    const takt::Status status{
        parse_gui_config(std::string_view{buffer.data(), count.value()}, base_directory, config, error_line)};
    // The file may hold ssh.password: its bytes are not left on the stack.
    volatile char* const bytes{buffer.data()};
    for (std::size_t i{0U}; i < buffer.size(); ++i) {
        bytes[i] = '\0';
    }
    return status;
}

}  // namespace logw
