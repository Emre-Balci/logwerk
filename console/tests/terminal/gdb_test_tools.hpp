// The tests' tools for gdb runs (test_gdb_run.cpp, test_gdb_session.cpp): a command whose output lines are gathered on
// a thread of its own, and whether gdb and gdbserver are installed.
#ifndef LOGW_TESTS_GDB_TEST_TOOLS_HPP
#define LOGW_TESTS_GDB_TEST_TOOLS_HPP

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "logw/terminal/gdb.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/tail.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"

namespace gdb_test {

/// Runs a command and gathers its output's lines on a thread of its own, until its end.
class Collector final {
public:
    Collector() = default;
    ~Collector() {
        stop();
    }
    Collector(const Collector&) = delete;
    Collector(Collector&&) = delete;
    Collector& operator=(const Collector&) = delete;
    Collector& operator=(Collector&&) = delete;

    bool start(const std::string& command) {
        if (!takt::is_ok(child_.start(command, output_))) {
            return false;
        }
        reader_ = std::thread{[this]() noexcept { read(); }};
        return true;
    }

    /// Waits at most @p seconds for a line that begins with @p prefix. @return it, or "".
    std::string wait_for(const std::string_view prefix, const std::uint32_t seconds) {
        // Bounded: 50 checks a second.
        for (std::uint32_t step{0U}; step < (seconds * 50U); ++step) {
            {
                const std::lock_guard<std::mutex> lock{mutex_};
                for (const std::string& line : lines_) {
                    if (line.substr(0U, prefix.size()) == prefix) {
                        return line;
                    }
                }
            }
            if (ended_.load()) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
        }
        return std::string{};
    }

    /// Waits at most @p seconds for the end of the output. @return whether it ended.
    bool wait_end(const std::uint32_t seconds) {
        // Bounded: 50 checks a second.
        for (std::uint32_t step{0U}; (step < (seconds * 50U)) && !ended_.load(); ++step) {
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
        }
        return ended_.load();
    }

    std::vector<std::string> lines() const {
        const std::lock_guard<std::mutex> lock{mutex_};
        return lines_;
    }

    /// Ends the command if it still runs, and waits for it. @return its exit code (-1 if none was started).
    std::int32_t stop() {
        std::int32_t code{-1};
        if (child_.started()) {
            if (!ended_.load()) {
                child_.terminate(true);
            }
            if (reader_.joinable()) {
                reader_.join();
            }
            static_cast<void>(child_.wait(std::chrono::milliseconds{5000}, code));
            static_cast<void>(output_.close());
        }
        return code;
    }

private:
    static void take(std::string_view line, void* const context) noexcept {
        Collector* const self{static_cast<Collector*>(context)};
        // Bounded by the line.
        while (!line.empty() && (line.back() == '\r')) {
            line.remove_suffix(1U);
        }
        const std::lock_guard<std::mutex> lock{self->mutex_};
        self->lines_.emplace_back(line);
    }

    void read() noexcept {
        std::array<std::uint8_t, 4096U> buffer{};
        bool ended{false};
        // Until the command's output ends.
        while (!ended) {
            const takt::Result<std::size_t> got{output_.read(takt::Span<std::uint8_t>{buffer.data(), buffer.size()})};
            ended = !got.has_value() || (got.value() == 0U);
            if (!ended) {
                // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the pipe's bytes are text.
                splitter_.feed(std::string_view{reinterpret_cast<const char*>(buffer.data()), got.value()}, &take,
                               this);
            }
        }
        splitter_.finish(&take, this);
        ended_.store(true);
    }

    logw::ChildProcess child_{};
    takt::File output_{};
    logw::LineSplitter splitter_{};
    std::thread reader_{};
    mutable std::mutex mutex_{};
    std::vector<std::string> lines_{};
    std::atomic<bool> ended_{false};
};

/// Whether gdb and gdbserver are installed here.
/// gdbserver on this machine for one connection at 127.0.0.1 and a port it picks and says ("Listening on port N"),
/// running @p program: these tests connect gdb to it straight. (Over SSH, gdbserver_command() speaks on its standard
/// input and output instead, which only an SSH channel carries: test_ssh_tunnel.cpp.)
inline std::string tcp_gdbserver_command(const std::string& program) {
    std::string quoted{};
    static_cast<void>(logw::quote_shell_argument(program, logw::Shell::kPosix, quoted));
    return "exec gdbserver --once 127.0.0.1:0 " + quoted;
}

inline bool tools_installed() {
    Collector check{};
    if (!check.start("command -v gdb > /dev/null 2>&1 && command -v gdbserver > /dev/null 2>&1")) {
        return false;
    }
    static_cast<void>(check.wait_end(10U));
    return check.stop() == 0;
}

}  // namespace gdb_test

#endif  // LOGW_TESTS_GDB_TEST_TOOLS_HPP
