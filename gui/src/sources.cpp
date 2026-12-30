/// @file sources.cpp
/// @brief logwerk-gui's sources: see sources.hpp.

#include "sources.hpp"

#include <atomic>
#include <chrono>
#include <memory>
#include <new>
#include <thread>
#include <utility>
#include <vector>

#include "logw/log/inbox.hpp"
#include "logw/log/logger.hpp"
#include "logw/terminal/command_options.hpp"
#include "logw/terminal/demo_records.hpp"
#include "logw/terminal/tail.hpp"
#include "takt/file/file.hpp"

namespace logw::gui {
namespace {

/// Lines tail's inbox holds between two frames.
constexpr std::size_t kInboxLines{8192U};

// Static storage: logwerk embeds its queue, and a reader blocked on a pipe may outlive stop_source().
Logger<16384U> g_demo_log{};

/// What tail's reader uses: only this, so that a reader left blocked on a pipe (stop_source()) never touches an
/// object destroyed when main() returns.
struct TailState final {
    LineInbox inbox{};
    LineFormat format{};
    takt::File file{};
    std::unique_ptr<LineSplitter> splitter{};
    std::atomic<bool> stop{false};
    std::atomic<bool> done{false};
};
// On the heap, made by start_source(): deleted by stop_source() once its reader is joined, and never freed when the
// reader is left blocked on standard input (a leak on purpose: the reader may run on while the process exits and
// its static objects are destroyed; the pointer stays here, so it is still reachable).
TailState* g_tail{nullptr};

struct Running final {
    bool started{false};
    bool none{false};
    bool tail{false};
    bool from_stdin{false};
    std::atomic<bool> stop{false};
    std::vector<std::thread> threads{};
};
Running g_running{};

void read_input(TailState* const tail, const TailOptions options) noexcept {
    static_cast<void>(read_stream(tail->file, *tail->splitter, tail->format, tail->inbox, options, tail->stop));
    tail->done.store(true);
}

takt::Status start_tail(const SourceSettings& settings, LineFormat&& format, std::string& error) noexcept {
    g_tail = new (std::nothrow) TailState{};
    if (g_tail == nullptr) {
        return takt::Status::kResourceLimit;
    }
    g_tail->format = std::move(format);
    takt::Status status{g_tail->inbox.init(kInboxLines, settings.max_line)};
    if (takt::is_ok(status)) {
        g_tail->splitter.reset(new (std::nothrow) LineSplitter{settings.max_line});
        status = (g_tail->splitter == nullptr) ? takt::Status::kResourceLimit : takt::Status::kOk;
    }
    g_running.from_stdin = (settings.path == "-");
    if (takt::is_ok(status)) {
        if (g_running.from_stdin) {
            status = console::standard_input_is_terminal() ? takt::Status::kInvalidArgument
                                                           : console::adopt_standard_input(g_tail->file);
            if (!takt::is_ok(status)) {
                error = "tail - reads a pipe: run it as  your-program 2>&1 | logwerk-gui tail -";
            }
        } else {
            status = g_tail->file.open(settings.path.c_str(), takt::FileOptions{});
            if (!takt::is_ok(status)) {
                error = "cannot open " + settings.path + ": " + std::string{takt::to_string(status)};
            }
        }
    }
    if (takt::is_ok(status)) {
        const TailOptions options{!g_running.from_stdin, kTailPollInterval};
        g_running.threads.emplace_back(&read_input, g_tail, options);
    }
    return status;
}

void start_demo(const SourceSettings& settings) noexcept {
    g_demo_log.set_enabled_levels(settings.enabled);
    const std::size_t custom{settings.custom_levels};
    const std::chrono::microseconds pause{1000000 / static_cast<std::int64_t>(settings.rate)};
    for (std::uint32_t worker{0U}; worker < settings.threads; ++worker) {
        g_running.threads.emplace_back([worker, pause, custom]() noexcept {
            DemoRandom random{worker + 1U};
            std::uint64_t sequence{0U};
            // Not bounded by a count: one record per round until stop_source().
            while (!g_running.stop.load(std::memory_order_relaxed)) {
                log_demo_record(g_demo_log, worker, sequence, random, custom);
                ++sequence;
                std::this_thread::sleep_for(pause);
            }
        });
    }
}

}  // namespace

takt::Status start_source(const SourceSettings& settings, LineFormat&& format, std::string& error) noexcept {
    if (g_running.started) {
        return takt::Status::kAlreadyRunning;
    }
    g_running.started = true;
    g_running.none = settings.none;
    g_running.tail = settings.tail;
    takt::Status status{takt::Status::kOk};
    if (settings.none) {
        // Nothing runs until the window starts a command.
    } else if (settings.tail) {
        status = start_tail(settings, std::move(format), error);
    } else {
        start_demo(settings);
    }
    return status;
}

ViewSource started_source() noexcept {
    ViewSource source{};
    if (g_running.tail) {
        if (g_tail != nullptr) {
            source = view_source(g_tail->inbox);
        }
    } else if (!g_running.none) {
        source = view_source(g_demo_log);
    } else {
        // None: nothing to drain.
    }
    return source;
}

void stop_source() noexcept {
    g_running.stop.store(true);
    if (g_tail != nullptr) {
        g_tail->stop.store(true);
    }
    bool detached{false};
    for (std::thread& thread : g_running.threads) {
        if (thread.joinable()) {
            // A reader of standard input may be blocked in a read that nothing can wake: it ends with the process,
            // and uses only *g_tail, which is then never freed.
            if (g_running.tail && g_running.from_stdin && (g_tail != nullptr) && !g_tail->done.load()) {
                thread.detach();
                detached = true;
            } else {
                thread.join();
            }
        }
    }
    g_running.threads.clear();
    if ((g_tail != nullptr) && !detached) {
        if (g_running.from_stdin) {
            static_cast<void>(g_tail->file.release());  // Standard input is not closed.
        }
        delete g_tail;
        g_tail = nullptr;
    }
}

}  // namespace logw::gui
