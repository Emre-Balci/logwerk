#include "logw/terminal/command_options.hpp"

#if defined(_WIN32)
// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "logw/log/line_format.hpp"
#include "logw/terminal/text_banner.hpp"
#include "logw/view/banner.hpp"
#include "logw/view/text_banner.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/file.hpp"
#include "takt/protocol/text.hpp"

namespace logw::console {

/// Whether the environment variable @p name is set to a non-empty value (https://no-color.org).
bool environment_is_set(const char* const name) noexcept {
    bool set{false};
#if defined(_WIN32)
    // MSVC deprecates getenv() (C4996): _dupenv_s() copies the value instead.
    char* value{nullptr};
    std::size_t length{0U};
    if ((::_dupenv_s(&value, &length, name) == 0) && (value != nullptr)) {
        set = value[0] != '\0';
    }
    std::free(value);
#else
    const char* const value{std::getenv(name)};
    set = (value != nullptr) && (value[0] != '\0');
#endif
    return set;
}

namespace {

/// --banner-text=<text> with --banner-font, --banner-spacing and --banner-ink (text_banner.hpp) into @p banner.
takt::Status read_text_banner(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                              const std::string_view text, Banner& banner) noexcept {
    TextBannerSettings settings{};
    settings.text = std::string{text};
    const takt::Result<std::string_view> font{arguments.option("banner-font")};
    const takt::Result<std::uint32_t> spacing{arguments.unsigned_option<std::uint32_t>("banner-spacing", 1U)};
    const takt::Result<std::string_view> ink{arguments.option("banner-ink")};
    if (font.has_value() && !takt::is_ok(parse_banner_font(font.value(), settings))) {
        out.line(std::string_view{"error: --banner-font must be logwerk, block, big or a FIGlet font file"});
        return takt::Status::kInvalidArgument;
    }
    if (!spacing.has_value() || (spacing.value() > kMaxTextBannerSpacing)) {
        out.line(std::string_view{"error: --banner-spacing must be 0 to 8"});
        return takt::Status::kInvalidArgument;
    }
    if (ink.has_value() && !valid_banner_ink(ink.value())) {
        out.line(std::string_view{"error: --banner-ink must be one character (not a space)"});
        return takt::Status::kInvalidArgument;
    }
    settings.spacing = spacing.value();
    if (ink.has_value()) {
        settings.ink = std::string{ink.value()};
    }
    const takt::Status status{make_text_banner(settings, banner)};
    if (status == takt::Status::kNotSupported) {
        out.line(
            std::string_view{"error: this build has no block, big or FIGlet banners (it was built "
                             "without letterwerk); --banner-font=logwerk works"});
    } else if (!takt::is_ok(status)) {
        out.line(std::string_view{"error: cannot draw the banner text:"});
        out.line(std::string_view{takt::to_string(status)});
    } else {
        // Drawn.
    }
    return status;
}

/// --banner=<file>|none into @p banner (none: no banner).
takt::Status read_banner_file(const takt::CommandOutput& out, const std::string_view value, Banner& banner) noexcept {
    if (value == "none") {
        banner = Banner{};
        return takt::Status::kOk;
    }
    const std::string path{value};
    const takt::Status status{load_banner_file(path.c_str(), banner)};
    if (!takt::is_ok(status)) {
        out.line(std::string_view{"error: cannot read the banner file:"});
        out.line(std::string_view{takt::to_string(status)});
    }
    return status;
}

/// --banner-image=<picture> at most @p rows rows into @p picture.
takt::Status read_picture(const takt::CommandOutput& out, const std::string_view value, const std::uint32_t rows,
                          std::unique_ptr<PictureBanner>& picture) noexcept {
    picture.reset(new (std::nothrow) PictureBanner{rows});
    if (picture == nullptr) {
        return takt::Status::kResourceLimit;
    }
    const std::string path{value};
    const takt::Status status{picture->load(path.c_str())};
    if (status == takt::Status::kNotSupported) {
        out.line(std::string_view{"error: this build has no picture banners (it was built without letterwerk)"});
    } else if (!takt::is_ok(status)) {
        out.line(std::string_view{"error: cannot read the picture:"});
        out.line(std::string_view{takt::to_string(status)});
    } else {
        // Loaded.
    }
    return status;
}

}  // namespace

takt::Status read_banner_options(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                                 ViewOptions& view, std::unique_ptr<PictureBanner>& picture) noexcept {
    takt::Status status{takt::Status::kOk};
    const takt::Result<std::string_view> banner{arguments.option("banner")};
    const takt::Result<std::string_view> image{arguments.option("banner-image")};
    const takt::Result<std::string_view> text{arguments.option("banner-text")};
    const takt::Result<std::string_view> layout_name{arguments.option("banner-layout")};
    const takt::Result<std::uint32_t> rows{
        arguments.unsigned_option<std::uint32_t>("banner-rows", kDefaultPictureRows)};
    BannerLayout layout{BannerLayout::kRight};
    if (!rows.has_value() || (rows.value() == 0U) || (rows.value() > kMaxPictureRows)) {
        out.line(std::string_view{"error: --banner-rows must be 1 to 64"});
        status = takt::Status::kInvalidArgument;
    } else if (banner.has_value() && text.has_value()) {
        out.line(std::string_view{"error: give one of --banner and --banner-text (either can go with --banner-image)"});
        status = takt::Status::kInvalidArgument;
    } else if (layout_name.has_value() && !parse_banner_layout(layout_name.value(), layout)) {
        out.line(std::string_view{"error: --banner-layout must be right, below or above"});
        status = takt::Status::kInvalidArgument;
    } else if (text.has_value()) {
        status = read_text_banner(arguments, out, text.value(), view.banner);
    } else if (banner.has_value()) {
        status = read_banner_file(out, banner.value(), view.banner);
    } else {
        view.banner = image.has_value() ? Banner{} : default_banner();
    }
    if (takt::is_ok(status) && image.has_value()) {
        // The text, if any, goes with the picture: run_view() draws them again together at every size.
        status = read_picture(out, image.value(), rows.value(), picture);
        if (takt::is_ok(status)) {
            picture->set_text(view.banner, layout);
            view.banner_maker = banner_maker(*picture);
        }
    }
    return status;
}

takt::Status print_screen(const LogStore& store, const ViewOptions& view, const Size size,
                          const takt::CommandOutput& out) noexcept {
    ViewOptions sized{view};
    if (view.banner_maker.make != nullptr) {
        Banner made{};
        if (takt::is_ok(view.banner_maker.make(view.banner_maker.context, size, view.min_log_rows, made))) {
            sized.banner = std::move(made);
        }
    }
    sized.color = ColorMode::kNone;
    Frame frame{};
    std::string encoded{};
    const takt::Status status{render_screen(store, sized, size, 0, false, frame, encoded, std::string_view{}, false)};
    if (takt::is_ok(status)) {
        for (std::uint32_t y{0U}; y < frame.size().rows; ++y) {
            out.line(frame.row_text(y));
        }
    }
    return status;
}

bool parse_size(const std::string_view text, Size& size) noexcept {
    const std::size_t separator{text.find('x')};
    bool ok{separator != std::string_view::npos};
    if (ok) {
        const std::string_view column_text{text.substr(0U, separator)};
        const std::string_view row_text{text.substr(separator + 1U)};
        const takt::Result<std::uint32_t> columns{
            takt::parse_unsigned<std::uint32_t>(takt::Span<const char>{column_text.data(), column_text.size()})};
        const takt::Result<std::uint32_t> rows{
            takt::parse_unsigned<std::uint32_t>(takt::Span<const char>{row_text.data(), row_text.size()})};
        ok = columns.has_value() && rows.has_value() && (columns.value() > 0U) && (rows.value() > 0U) &&
             (columns.value() <= kMaxFrameColumns) && (rows.value() <= kMaxFrameRows);
        if (ok) {
            size = Size{columns.value(), rows.value()};
        }
    }
    return ok;
}

/// Whether standard input is a terminal (then there is nothing to read from it: tail - needs a pipe or a file).
bool standard_input_is_terminal() noexcept {
#if defined(_WIN32)
    DWORD mode{0U};
    return ::GetConsoleMode(::GetStdHandle(STD_INPUT_HANDLE), &mode) != FALSE;
#else
    return ::isatty(STDIN_FILENO) != 0;
#endif
}

takt::Status adopt_standard_input(takt::File& file) noexcept {
#if defined(_WIN32)
    return file.adopt(::GetStdHandle(STD_INPUT_HANDLE));
#else
    return file.adopt(STDIN_FILENO);
#endif
}

namespace {

/// "error: <what> file <path>[, line N]: <status>".
void file_error(const takt::CommandOutput& out, const std::string_view what, const std::string& path,
                const std::size_t error_line, const takt::Status status) noexcept {
    std::string message{"error: "};
    message.append(what);
    message.append(" file ");
    message.append(path);
    if (error_line > 0U) {
        message.append(", line ");
        message.append(std::to_string(error_line));
    }
    message.append(": ");
    message.append(takt::to_string(status));
    out.line(std::string_view{message});
}

}  // namespace

takt::Status read_levels(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                         LevelSet& levels) noexcept {
    const takt::Result<std::string_view> option{arguments.option("levels")};
    std::string path{};
    if (option.has_value()) {
        if (option.value() == "none") {
            levels = builtin_levels();
            return takt::Status::kOk;
        }
        path = std::string{option.value()};
    } else {
        const std::string fallback{kDefaultLevelsFile};
        const takt::Result<bool> exists{takt::file_exists(fallback.c_str())};
        if (!exists.has_value() || !exists.value()) {
            return takt::Status::kOk;
        }
        path = fallback;
    }
    std::size_t error_line{0U};
    const takt::Status status{load_levels(path.c_str(), levels, error_line)};
    if (!takt::is_ok(status)) {
        file_error(out, "levels", path, error_line, status);
    }
    return status;
}

takt::Status read_min_level(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                            const LevelSet& levels, std::uint32_t& mask) noexcept {
    mask = levels.mask();
    const takt::Result<std::string_view> option{arguments.option("level")};
    if (!option.has_value()) {
        return takt::Status::kOk;
    }
    Level level{Level::kInfo};
    if (!levels.find(option.value(), level) || !levels.contains(level)) {
        std::string message{"error: --level must be one of:"};
        for (std::size_t i{0U}; i < levels.size(); ++i) {
            message.push_back(' ');
            for (const char character : levels.name(levels.at(i))) {
                message.push_back(((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a')
                                                                             : character);
            }
        }
        out.line(std::string_view{message});
        return takt::Status::kInvalidArgument;
    }
    mask = levels.mask_from(level);
    return takt::Status::kOk;
}

/// --format=<file>|none, or logwerk-format.conf in the working directory when it exists.
takt::Status read_format(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                         const LevelSet& levels, LineFormat& format, std::string* const used_path) noexcept {
    format.levels = levels;
    if (used_path != nullptr) {
        used_path->clear();
    }
    const takt::Result<std::string_view> option{arguments.option("format")};
    std::string path{};
    if (option.has_value()) {
        if (option.value() == "none") {
            return takt::Status::kOk;
        }
        path = std::string{option.value()};
    } else {
        const std::string fallback{kDefaultFormatFile};
        const takt::Result<bool> exists{takt::file_exists(fallback.c_str())};
        if (!exists.has_value() || !exists.value()) {
            return takt::Status::kOk;
        }
        path = fallback;
    }
    if (used_path != nullptr) {
        *used_path = path;
    }
    std::size_t error_line{0U};
    const takt::Status status{load_line_format(path.c_str(), format, error_line, levels)};
    if (!takt::is_ok(status)) {
        file_error(out, "format", path, error_line, status);
    }
    return status;
}

takt::Status read_autosave(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                           const LevelSet& levels, AutoSaveConfig& config) noexcept {
    const takt::Result<std::string_view> path{arguments.option("autosave")};
    if (!path.has_value() || (path.value() == "none")) {
        return takt::Status::kOk;
    }
    if (path.value().empty()) {
        out.line(std::string_view{"error: --autosave needs a file"});
        return takt::Status::kInvalidArgument;
    }
    if (path.value().size() > kMaxAutoSavePathBytes) {
        out.line(std::string_view{"error: --autosave: the path is longer than 4096 bytes"});
        return takt::Status::kResourceLimit;
    }
    AutoSaveConfig read{};
    read.path = std::string{path.value()};
    const takt::Result<std::uint32_t> every{arguments.unsigned_option<std::uint32_t>("autosave-every", read.every)};
    if (!every.has_value() || (every.value() < 1U) || (every.value() > kMaxAutoSaveEvery)) {
        out.line(std::string_view{"error: --autosave-every must be 1 to 1000000"});
        return takt::Status::kInvalidArgument;
    }
    read.every = every.value();
    read.mode = arguments.has_flag("autosave-new-file") ? AutoSaveMode::kNewFile : AutoSaveMode::kAppend;
    read.all_lines = !arguments.has_flag("autosave-levels-only");
    const takt::Result<std::string_view> names{arguments.option("autosave-levels")};
    // Bounded by the text's length: each round takes one name and its comma.
    std::string_view rest{names.has_value() ? names.value() : std::string_view{}};
    while (!rest.empty()) {
        const std::size_t comma{rest.find(',')};
        std::string_view name{rest.substr(0U, comma)};
        rest = (comma == std::string_view::npos) ? std::string_view{} : rest.substr(comma + 1U);
        while (!name.empty() && (name.front() == ' ')) {
            name.remove_prefix(1U);
        }
        while (!name.empty() && (name.back() == ' ')) {
            name.remove_suffix(1U);
        }
        Level level{Level::kInfo};
        if (!levels.find(name, level) || !levels.contains(level)) {
            out.line("error: --autosave-levels: no level \"" + std::string{name} + "\"");
            return takt::Status::kInvalidArgument;
        }
        read.level_files |= 1U << level_index(level);
    }
    if (!read.all_lines && (read.level_files == 0U)) {
        out.line(std::string_view{"error: --autosave-levels-only needs --autosave-levels"});
        return takt::Status::kInvalidArgument;
    }
    config = read;
    return takt::Status::kOk;
}

takt::Status start_autosave(const AutoSaveConfig& config, const takt::CommandOutput& out, AutoSave& autosave) noexcept {
    if (config.path.empty()) {
        return takt::Status::kOk;
    }
    const takt::Status status{autosave.start(config)};
    if (!takt::is_ok(status)) {
        out.line("error: autosave: " + std::string{takt::to_string(status)});
    }
    return status;
}

takt::Status finish_autosave(AutoSave& autosave, const takt::CommandOutput& out) noexcept {
    if (autosave.config().path.empty()) {
        return takt::Status::kOk;
    }
    static_cast<void>(autosave.stop());
    const takt::Status error{autosave.error()};
    if (!takt::is_ok(error)) {
        out.line("error: autosave stopped (" + std::string{takt::to_string(error)} + "): " + autosave.error_file());
    } else if (autosave.last_file().empty()) {
        out.line(std::string_view{"autosave: no lines saved"});
    } else {
        out.line("autosave: " + std::to_string(autosave.saved_lines()) + " lines saved, last file " +
                 autosave.last_file());
    }
    return error;
}

namespace {

/// Splits @p list at its commas into levels of @p levels (spaces around each name ignored) and turns them off in
/// @p shown. Writes "error: --<option>: no level ..." for one not in use.
takt::Status read_level_list(const std::string_view option, std::string_view list, const LevelSet& levels,
                             const takt::CommandOutput& out, std::array<bool, kMaxLevels>& shown) noexcept {
    // Bounded by the text's length: each round takes one name and its comma.
    while (!list.empty()) {
        const std::size_t comma{list.find(',')};
        std::string_view name{list.substr(0U, comma)};
        list = (comma == std::string_view::npos) ? std::string_view{} : list.substr(comma + 1U);
        while (!name.empty() && (name.front() == ' ')) {
            name.remove_prefix(1U);
        }
        while (!name.empty() && (name.back() == ' ')) {
            name.remove_suffix(1U);
        }
        Level level{Level::kInfo};
        if (!levels.find(name, level) || !levels.contains(level)) {
            out.line("error: --" + std::string{option} + ": no level \"" + std::string{name} + "\"");
            return takt::Status::kInvalidArgument;
        }
        shown[level_index(level)] = false;
    }
    return takt::Status::kOk;
}

/// Every --filter-out=<text> of @p arguments, in order, into @p words (anywhere; @p match_case).
takt::Status read_filter_out(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                             const bool match_case, std::vector<FilterOut>& words) noexcept {
    constexpr std::string_view kFilterOut{"--filter-out="};
    for (const std::string_view token : arguments.tokens()) {
        if ((token.size() < kFilterOut.size()) || (token.substr(0U, kFilterOut.size()) != kFilterOut)) {
            continue;
        }
        const std::string_view word{token.substr(kFilterOut.size())};
        if (word.empty()) {
            out.line(std::string_view{"error: --filter-out needs a text"});
            return takt::Status::kInvalidArgument;
        }
        if (word.size() > kMaxFilterTextBytes) {
            out.line(std::string_view{"error: --filter-out: the text is longer than 256 bytes"});
            return takt::Status::kResourceLimit;
        }
        if (words.size() >= kMaxFilterOuts) {
            out.line(std::string_view{"error: --filter-out may be given at most 64 times"});
            return takt::Status::kResourceLimit;
        }
        words.push_back(FilterOut{std::string{word}, FilterField::kAnywhere, 0U, match_case});
    }
    return takt::Status::kOk;
}

}  // namespace

takt::Status read_browse_options(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                                 const LevelSet& levels, BrowseSettings& settings) noexcept {
    BrowseSettings read{};
    read.match_case = arguments.has_flag("match-case");
    read.filter = arguments.has_flag("filter");
    const takt::Result<std::string_view> search{arguments.option("search")};
    if (search.has_value()) {
        if (search.value().empty()) {
            out.line(std::string_view{"error: --search needs a text"});
            return takt::Status::kInvalidArgument;
        }
        if (search.value().size() > kMaxFilterTextBytes) {
            out.line(std::string_view{"error: --search: the text is longer than 256 bytes"});
            return takt::Status::kResourceLimit;
        }
        read.search = std::string{search.value()};
    }
    if (read.filter && read.search.empty()) {
        out.line(std::string_view{"error: --filter shows the lines with the search: give --search=<text> too"});
        return takt::Status::kInvalidArgument;
    }
    const takt::Status words{read_filter_out(arguments, out, read.match_case, read.out)};
    if (!takt::is_ok(words)) {
        return words;
    }
    const takt::Result<std::string_view> hidden{arguments.option("hide-levels")};
    if (hidden.has_value()) {
        const takt::Status status{read_level_list("hide-levels", hidden.value(), levels, out, read.levels)};
        if (!takt::is_ok(status)) {
            return status;
        }
    }
    const takt::Result<std::string_view> path{arguments.option("export")};
    if (path.has_value()) {
        if (path.value().empty()) {
            out.line(std::string_view{"error: --export needs a file"});
            return takt::Status::kInvalidArgument;
        }
        if (path.value().size() > kMaxExportPathBytes) {
            out.line(std::string_view{"error: --export: the path is longer than 1024 bytes"});
            return takt::Status::kResourceLimit;
        }
        read.export_path = std::string{path.value()};
    }
    settings = std::move(read);
    return takt::Status::kOk;
}

takt::Status finish_export(const LogBrowser& browser, const std::string_view path,
                           const takt::CommandOutput& out) noexcept {
    if (!browser.exported_at_exit()) {
        return takt::Status::kOk;
    }
    const takt::Status status{browser.exit_export_status()};
    if (takt::is_ok(status)) {
        out.line("export: " + std::to_string(browser.exit_export_lines()) + " lines to " + std::string{path});
    } else {
        out.line("error: export to " + std::string{path} + ": " + std::string{takt::to_string(status)});
    }
    return status;
}

}  // namespace logw::console
