/// @file tail_command.cpp
/// @brief `logwerk tail <file | ->`: shows another program's log lines on the screen — a log file
///        followed as it grows, or standard input (`app 2>&1 | logwerk tail -`). Each line's level and
///        message come from a format file (log/line_format.hpp) or are guessed.

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <thread>

#include "commands.hpp"
#include "logw/log/autosave.hpp"
#include "logw/log/inbox.hpp"
#include "logw/log/line_format.hpp"
#include "logw/log/store.hpp"
#include "logw/log/wall_clock.hpp"
#include "logw/terminal/browse.hpp"
#include "logw/terminal/command_options.hpp"
#include "logw/terminal/picture.hpp"
#include "logw/terminal/tail.hpp"
#include "logw/terminal/terminal.hpp"
#include "logw/terminal/view.hpp"
#include "takt/file/file.hpp"

namespace logw::console {
namespace {

/// Lines the inbox holds between two frames.
constexpr std::size_t kInboxLines{8192U};
/// Largest --max-line: the inbox reserves kInboxLines lines of this size (64 MiB at most).
constexpr std::size_t kMaxLineOption{8192U};

constexpr std::array<std::string_view, 9U> kKnownOptions{
    {"format", "levels", "history", "fps", "min-log-rows", "no-color", "no-time", "snapshot", "max-line"}};

/// What the reading thread uses. On the heap, and never freed when the thread is left running: a thread blocked
/// reading standard input is left when the view ends (nothing can wake it portably), and the process then ends
/// with it — if the pipe brings a line meanwhile, the thread still finds its state (and standard input) there,
/// rather than objects that static destructors have freed.
struct TailState final {
    LineInbox inbox{};
    LineFormat format{};
    takt::File file{};
    std::unique_ptr<LineSplitter> splitter{};
    std::atomic<bool> stop{false};
    std::atomic<bool> done{false};
    takt::Status read_status{takt::Status::kOk};  // Written by the reading thread before done.
};
TailState* g_tail{nullptr};   // run_tail()'s; left to the reading thread when it is detached.
bool g_tail_detached{false};  // The reading thread was left running: g_tail is never deleted.

struct TailSettings final {
    ViewOptions view{};
    std::unique_ptr<PictureBanner> picture{};
    std::string path{};
    bool from_stdin{false};
    bool snapshot{false};
    Size snapshot_size{};
    std::size_t max_line{kDefaultTailLineBytes};
    AutoSaveConfig autosave_config{};  ///< --autosave; no path for none.
    AutoSave autosave{};               ///< view.autosave points to it.
    BrowseSettings browse{};           ///< --search, --filter, --filter-out, --hide-levels, --export.
    LogBrowser browser{};              ///< view.browser points to it.
};

takt::Status read_settings(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                           TailSettings& settings) noexcept {
    takt::Status status{takt::Status::kOk};
    for (const std::string_view token : arguments.tokens()) {
        if ((token.size() > 2U) && (token.substr(0U, 2U) == "--")) {
            const std::string_view name{token.substr(2U, token.find('=') - 2U)};
            bool known{false};
            for (const std::string_view option : kKnownOptions) {
                known = known || (option == name);
            }
            for (const std::string_view option : kBannerOptionNames) {
                known = known || (option == name);
            }
            for (const std::string_view option : kAutoSaveOptionNames) {
                known = known || (option == name);
            }
            for (const std::string_view option : kBrowseOptionNames) {
                known = known || (option == name);
            }
            if (!known && takt::is_ok(status)) {
                out.line(std::string_view{"error: unknown option (logwerk help tail lists them)"});
                status = takt::Status::kInvalidArgument;
            }
        }
    }
    if (takt::is_ok(status) && (arguments.positional_count() != 1U)) {
        out.line(std::string_view{"error: tail takes one file, or - for standard input"});
        status = takt::Status::kInvalidArgument;
    }
    if (takt::is_ok(status)) {
        const std::string_view source{arguments.positional(0U).value()};
        settings.from_stdin = (source == "-");
        settings.path = std::string{source};
    }

    const takt::Result<std::size_t> history{arguments.unsigned_option<std::size_t>("history", std::size_t{10000U})};
    const takt::Result<std::uint32_t> fps{arguments.unsigned_option<std::uint32_t>("fps", 30U)};
    const takt::Result<std::uint32_t> min_rows{arguments.unsigned_option<std::uint32_t>("min-log-rows", 3U)};
    const takt::Result<std::size_t> max_line{
        arguments.unsigned_option<std::size_t>("max-line", StoreConfig{}.max_message_bytes)};
    if (takt::is_ok(status)) {
        if (!history.has_value() || (history.value() == 0U) || (history.value() > kMaxHistoryLines)) {
            out.line(std::string_view{"error: --history must be 1 to 1000000"});
            status = takt::Status::kInvalidArgument;
        } else if (!fps.has_value() || (fps.value() < kMinFps) || (fps.value() > kMaxFps)) {
            out.line(std::string_view{"error: --fps must be 1 to 120"});
            status = takt::Status::kInvalidArgument;
        } else if (!min_rows.has_value() || (min_rows.value() == 0U) || (min_rows.value() > kMaxMinLogRows)) {
            out.line(std::string_view{"error: --min-log-rows must be 1 to 1000"});
            status = takt::Status::kInvalidArgument;
        } else if (!max_line.has_value() || (max_line.value() < kMinMessageBytes) ||
                   (max_line.value() > kMaxLineOption)) {
            out.line(std::string_view{"error: --max-line must be 16 to 8192"});
            status = takt::Status::kInvalidArgument;
        } else {
            settings.view.store.history_lines = history.value();
            settings.view.store.max_message_bytes = max_line.value();
            settings.view.fps = fps.value();
            settings.view.min_log_rows = min_rows.value();
            settings.max_line = max_line.value();
        }
    }

    const takt::Result<std::string_view> snapshot{arguments.option("snapshot")};
    if (takt::is_ok(status) && snapshot.has_value()) {
        settings.snapshot = true;
        if (!parse_size(snapshot.value(), settings.snapshot_size)) {
            out.line(std::string_view{"error: --snapshot must be <columns>x<rows>, e.g. 80x24"});
            status = takt::Status::kInvalidArgument;
        }
    }
    if (arguments.has_flag("no-color") || environment_is_set("NO_COLOR") || settings.snapshot) {
        settings.view.color = ColorMode::kNone;
    }
    settings.view.show_time = !arguments.has_flag("no-time");
    if (takt::is_ok(status)) {
        status = read_banner_options(arguments, out, settings.view, settings.picture);
    }
    if (takt::is_ok(status)) {
        status = read_levels(arguments, out, settings.view.levels);
    }
    if (takt::is_ok(status)) {
        status = read_autosave(arguments, out, settings.view.levels, settings.autosave_config);
    }
    if (takt::is_ok(status)) {
        status = read_browse_options(arguments, out, settings.view.levels, settings.browse);
    }
    if (takt::is_ok(status)) {
        status = read_format(arguments, out, settings.view.levels, g_tail->format);
    }
    settings.view.columns = g_tail->format.column_names;
    return status;
}

/// Opens the input: the file, or standard input (which must not be the terminal).
takt::Status open_input(const TailSettings& settings, const takt::CommandOutput& out) noexcept {
    takt::Status status{takt::Status::kOk};
    if (settings.from_stdin) {
        if (standard_input_is_terminal()) {
            out.line(std::string_view{"error: tail - reads a pipe: run it as  your-program 2>&1 | logwerk tail -"});
            status = takt::Status::kInvalidArgument;
        } else {
            status = adopt_standard_input(g_tail->file);
        }
    } else {
        status = g_tail->file.open(settings.path.c_str(), takt::FileOptions{});
        if (!takt::is_ok(status)) {
            out.line(std::string_view{"error: cannot open the file:"});
            out.line(std::string_view{takt::to_string(status)});
        }
    }
    return status;
}

/// The reading thread's work.
void read_input(const TailOptions options) noexcept {
    g_tail->read_status =
        read_stream(g_tail->file, *g_tail->splitter, g_tail->format, g_tail->inbox, options, g_tail->stop);
    g_tail->done.store(true);
}

/// --snapshot: reads the whole input (without following), then prints one screen; --autosave saves every line.
takt::Status print_snapshot(TailSettings& settings, const takt::CommandOutput& out) noexcept {
    LogStore store{};
    takt::Status status{store.init(settings.view.store)};
    store.set_levels(settings.view.levels);
    store.set_columns(settings.view.columns);
    const WallClock clock{WallClock::now()};
    if (takt::is_ok(status)) {
        std::thread reader{&read_input, TailOptions{false, kTailPollInterval}};
        const std::array<ViewSource, 1U> sources{{view_source(g_tail->inbox)}};
        // Drains while the reader runs, so that an input larger than the inbox is not dropped. Bounded by the
        // input: the reader ends at its end.
        const std::int32_t offset{local_utc_offset_minutes(unix_now_ms())};
        bool more{true};
        while (more) {
            const bool finished{g_tail->done.load()};
            takt::Status saved{takt::Status::kOk};
            const std::size_t drained{
                drain_and_save(sources, store, clock, kMaxDrainPerFrame, settings.autosave, offset, saved)};
            more = !finished || (drained > 0U);
            if (more && (drained == 0U)) {
                std::this_thread::sleep_for(std::chrono::milliseconds{2});
            }
        }
        reader.join();
        status = print_screen(store, settings.view, settings.snapshot_size, out);
        static_cast<void>(settings.browser.export_at_exit(store, offset));
    }
    return status;
}

takt::Status run_live(const TailSettings& settings, const takt::CommandOutput& out) noexcept {
    Terminal terminal{};
    takt::Status status{terminal.open()};
    if (status == takt::Status::kNotSupported) {
        out.line(std::string_view{"error: tail needs a terminal (or use --snapshot=<columns>x<rows>)"});
    }
    if (takt::is_ok(status)) {
        // A file is followed as it grows; standard input is read until it ends.
        std::thread reader{&read_input, TailOptions{!settings.from_stdin, kTailPollInterval}};
        const std::array<ViewSource, 1U> sources{{view_source(g_tail->inbox)}};
        const std::atomic<bool> never{false};
        status = run_view(terminal, settings.view, sources, never);
        g_tail->stop.store(true);
        if (settings.from_stdin && !g_tail->done.load()) {
            reader.detach();  // Blocked in a read of the pipe; it ends with the process (see TailState).
            g_tail_detached = true;
        } else {
            reader.join();
        }
        terminal.close();
    }
    return status;
}

}  // namespace

takt::Status run_tail(const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
    // NOLINTNEXTLINE(cppcoreguidelines-owning-memory): deleted below, or left to a detached reader (TailState).
    g_tail = new (std::nothrow) TailState{};
    g_tail_detached = false;
    if (g_tail == nullptr) {
        return takt::Status::kResourceLimit;
    }
    TailSettings settings{};
    takt::Status status{read_settings(arguments, out, settings)};
    settings.view.autosave = &settings.autosave;
    settings.view.browser = &settings.browser;
    settings.browser.configure(settings.browse);
    if (takt::is_ok(status)) {
        status = g_tail->inbox.init(kInboxLines, settings.max_line);
    }
    if (takt::is_ok(status)) {
        g_tail->splitter.reset(new (std::nothrow) LineSplitter{settings.max_line});
        status = (g_tail->splitter == nullptr) ? takt::Status::kResourceLimit : open_input(settings, out);
    }
    if (takt::is_ok(status)) {
        status = start_autosave(settings.autosave_config, out, settings.autosave);
    }
    if (takt::is_ok(status)) {
        status = settings.snapshot ? print_snapshot(settings, out) : run_live(settings, out);
    }
    const takt::Status exported{finish_export(settings.browser, settings.browse.export_path, out)};
    status = takt::is_ok(status) ? exported : status;
    const takt::Status saved{finish_autosave(settings.autosave, out)};
    status = takt::is_ok(status) ? saved : status;
    if (!g_tail_detached) {
        if (settings.from_stdin) {
            static_cast<void>(g_tail->file.release());  // Standard input is not closed.
        }
        delete g_tail;  // NOLINT(cppcoreguidelines-owning-memory): made above.
        g_tail = nullptr;
    }
    return status;
}

}  // namespace logw::console
