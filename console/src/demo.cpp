/// @file demo.cpp
/// @brief `logwerk demo`: several threads log at every level, and the view shows them — to try the screen
///        and its resizing. With --snapshot=<columns>x<rows> it draws one screen as plain text instead (no
///        terminal needed: for tests and for looking at a layout).

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "commands.hpp"
#include "logw/level/level.hpp"
#include "logw/log/autosave.hpp"
#include "logw/log/logger.hpp"
#include "logw/log/store.hpp"
#include "logw/log/wall_clock.hpp"
#include "logw/terminal/browse.hpp"
#include "logw/terminal/command_options.hpp"
#include "logw/terminal/demo_records.hpp"
#include "logw/terminal/terminal.hpp"
#include "logw/terminal/view.hpp"
#include "logw/view/banner.hpp"
#include "takt/protocol/text.hpp"

namespace logw::console {
namespace {

constexpr std::uint32_t kMaxThreads{16U};
constexpr std::uint32_t kMaxRate{100000U};
constexpr std::uint64_t kMaxSnapshotCount{1000000U};

// The demo's channel: static storage, as logwerk requires.
Logger<16384U> g_demo_log{};

/// How many of the user's own levels are in use (set before the producers start, read by them).
std::size_t g_custom_levels{0U};

/// Logs one record of a kind that fits its level.
void log_one(const std::uint32_t worker, const std::uint64_t sequence, DemoRandom& random) noexcept {
    log_demo_record(g_demo_log, worker, sequence, random, g_custom_levels);
}

/// The number of the user's own levels in @p levels.
std::size_t custom_level_count(const LevelSet& levels) noexcept {
    std::size_t count{0U};
    for (std::size_t i{0U}; i < levels.size(); ++i) {
        count += is_builtin(levels.at(i)) ? 0U : 1U;
    }
    return count;
}

struct DemoSettings final {
    ViewOptions view{};
    std::uint32_t threads{3U};
    std::uint32_t rate{20U};    ///< Records per second per thread.
    std::uint32_t enabled{0U};  ///< The levels logged (--level): Logger::set_enabled_levels().
    bool snapshot{false};
    Size snapshot_size{};
    std::uint64_t snapshot_count{50U};
    std::unique_ptr<PictureBanner> picture{};  ///< --banner-image; view.banner_maker points to it.
    AutoSaveConfig autosave_config{};          ///< --autosave; no path for none.
    AutoSave autosave{};                       ///< view.autosave points to it.
    BrowseSettings browse{};                   ///< --search, --filter, --filter-out, --hide-levels, --export.
    LogBrowser browser{};                      ///< view.browser points to it.
};

constexpr std::array<std::string_view, 11U> kKnownOptions{{"level", "levels", "history", "fps", "rate", "threads",
                                                           "no-color", "no-time", "snapshot", "count", "min-log-rows"}};

/// Reads the options; writes an error line and returns kInvalidArgument (or the banner file's error) on a bad one.
takt::Status read_settings(const takt::CommandArguments& arguments, const takt::CommandOutput& out,
                           DemoSettings& settings) noexcept {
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
                out.line(std::string_view{"error: unknown option (logwerk help demo lists them)"});
                status = takt::Status::kInvalidArgument;
            }
        } else if (takt::is_ok(status)) {
            out.line(std::string_view{"error: demo takes no arguments, only options"});
            status = takt::Status::kInvalidArgument;
        } else {
            // An error was already reported.
        }
    }

    const takt::Result<std::size_t> history{arguments.unsigned_option<std::size_t>("history", std::size_t{10000U})};
    const takt::Result<std::uint32_t> fps{arguments.unsigned_option<std::uint32_t>("fps", 30U)};
    const takt::Result<std::uint32_t> rate{arguments.unsigned_option<std::uint32_t>("rate", 20U)};
    const takt::Result<std::uint32_t> threads{arguments.unsigned_option<std::uint32_t>("threads", 3U)};
    const takt::Result<std::uint32_t> min_rows{arguments.unsigned_option<std::uint32_t>("min-log-rows", 3U)};
    const takt::Result<std::uint64_t> count{arguments.unsigned_option<std::uint64_t>("count", std::uint64_t{50U})};
    if (takt::is_ok(status)) {
        if (!history.has_value() || (history.value() == 0U) || (history.value() > kMaxHistoryLines)) {
            out.line(std::string_view{"error: --history must be 1 to 1000000"});
            status = takt::Status::kInvalidArgument;
        } else if (!fps.has_value() || (fps.value() < kMinFps) || (fps.value() > kMaxFps)) {
            out.line(std::string_view{"error: --fps must be 1 to 120"});
            status = takt::Status::kInvalidArgument;
        } else if (!rate.has_value() || (rate.value() == 0U) || (rate.value() > kMaxRate)) {
            out.line(std::string_view{"error: --rate must be 1 to 100000"});
            status = takt::Status::kInvalidArgument;
        } else if (!threads.has_value() || (threads.value() == 0U) || (threads.value() > kMaxThreads)) {
            out.line(std::string_view{"error: --threads must be 1 to 16"});
            status = takt::Status::kInvalidArgument;
        } else if (!min_rows.has_value() || (min_rows.value() == 0U) || (min_rows.value() > kMaxMinLogRows)) {
            out.line(std::string_view{"error: --min-log-rows must be 1 to 1000"});
            status = takt::Status::kInvalidArgument;
        } else if (!count.has_value() || (count.value() > kMaxSnapshotCount)) {
            out.line(std::string_view{"error: --count must be 0 to 1000000"});
            status = takt::Status::kInvalidArgument;
        } else {
            settings.view.store.history_lines = history.value();
            settings.view.fps = fps.value();
            settings.rate = rate.value();
            settings.threads = threads.value();
            settings.view.min_log_rows = min_rows.value();
            settings.snapshot_count = count.value();
        }
    }

    if (takt::is_ok(status)) {
        status = read_levels(arguments, out, settings.view.levels);
    }
    if (takt::is_ok(status)) {
        status = read_min_level(arguments, out, settings.view.levels, settings.enabled);
    }
    if (takt::is_ok(status)) {
        status = read_autosave(arguments, out, settings.view.levels, settings.autosave_config);
    }
    if (takt::is_ok(status)) {
        status = read_browse_options(arguments, out, settings.view.levels, settings.browse);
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
    return status;
}

/// --snapshot: fills a store with snapshot_count records from one deterministic producer and prints one screen;
/// --autosave saves every record.
takt::Status print_snapshot(DemoSettings& settings, const takt::CommandOutput& out) noexcept {
    LogStore store{};
    takt::Status status{store.init(settings.view.store)};
    store.set_levels(settings.view.levels);
    const WallClock clock{WallClock::now()};
    DemoRandom random{1U};
    const std::int32_t offset{local_utc_offset_minutes(unix_now_ms())};
    std::uint64_t remaining{settings.snapshot_count};
    std::uint64_t sequence{0U};
    while (takt::is_ok(status) && (remaining > 0U)) {
        const std::uint64_t batch{(remaining < 1024U) ? remaining : 1024U};  // Less than the queue holds.
        for (std::uint64_t i{0U}; i < batch; ++i) {
            log_one(0U, sequence, random);
            ++sequence;
        }
        remaining -= batch;
        const std::array<ViewSource, 1U> sources{{view_source(g_demo_log)}};
        takt::Status saved{takt::Status::kOk};
        static_cast<void>(drain_and_save(sources, store, clock, kMaxDrainPerFrame, settings.autosave, offset, saved));
    }
    if (takt::is_ok(status)) {
        status = print_screen(store, settings.view, settings.snapshot_size, out);
        static_cast<void>(settings.browser.export_at_exit(store, offset));
    }
    return status;
}

takt::Status run_live(const DemoSettings& settings, const takt::CommandOutput& out) noexcept {
    Terminal terminal{};
    takt::Status status{terminal.open()};
    if (status == takt::Status::kNotSupported) {
        out.line(std::string_view{"error: demo needs a terminal (or use --snapshot=<columns>x<rows>)"});
    }
    if (takt::is_ok(status)) {
        std::atomic<bool> stop{false};
        std::vector<std::thread> producers{};
        const std::chrono::microseconds pause{1000000 / static_cast<std::int64_t>(settings.rate)};
        for (std::uint32_t worker{0U}; worker < settings.threads; ++worker) {
            producers.emplace_back([worker, pause, &stop]() noexcept {
                DemoRandom random{worker + 1U};
                std::uint64_t sequence{0U};
                while (!stop.load(std::memory_order_relaxed)) {
                    log_one(worker, sequence, random);
                    ++sequence;
                    std::this_thread::sleep_for(pause);
                }
            });
        }
        const std::array<ViewSource, 1U> sources{{view_source(g_demo_log)}};
        const std::atomic<bool> never{false};
        status = run_view(terminal, settings.view, sources, never);
        stop.store(true);
        for (std::thread& producer : producers) {
            producer.join();
        }
        terminal.close();
    }
    return status;
}

}  // namespace

takt::Status run_demo(const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
    DemoSettings settings{};
    takt::Status status{read_settings(arguments, out, settings)};
    settings.view.autosave = &settings.autosave;
    settings.view.browser = &settings.browser;
    settings.browser.configure(settings.browse);
    if (takt::is_ok(status)) {
        status = start_autosave(settings.autosave_config, out, settings.autosave);
    }
    if (takt::is_ok(status)) {
        g_demo_log.set_enabled_levels(settings.enabled);
        g_custom_levels = custom_level_count(settings.view.levels);
        status = settings.snapshot ? print_snapshot(settings, out) : run_live(settings, out);
    }
    const takt::Status exported{finish_export(settings.browser, settings.browse.export_path, out)};
    status = takt::is_ok(status) ? exported : status;
    const takt::Status saved{finish_autosave(settings.autosave, out)};
    return takt::is_ok(status) ? saved : status;
}

}  // namespace logw::console
