// GdbSession: gdb in its machine interface, as the Debugger window drives it — run to main, a breakpoint by file and
// line, continue to it, continue to the crash — against WSL's (or any Linux's) gdbserver running gdb_crash_helper,
// connected straight to its port (DebugJob gives the tunnel's port instead). Linux only; it returns at once when gdb
// or gdbserver is not installed.
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "gdb_test_tools.hpp"
#include "logw/terminal/gdb.hpp"
#include "logw/terminal/gdb_session.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

/// Calls @p session.update() every 20 ms until @p done is true, at most @p seconds. @return done's last answer.
template <typename Done>
bool update_until(logw::GdbSession& session, const std::uint32_t seconds, Done done) {
    // Bounded: 50 rounds a second.
    for (std::uint32_t step{0U}; step < (seconds * 50U); ++step) {
        static_cast<void>(session.update());
        if (done()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
    static_cast<void>(session.update());
    return done();
}

}  // namespace

TEST_CASE(gdb_session_runs_to_main_a_breakpoint_and_the_crash) {
#if defined(LOGW_GDB_HELPER)
    if (!gdb_test::tools_installed()) {
        return;
    }
    logw::DebugSettings debug{};
    debug.program = LOGW_GDB_HELPER;
    debug.symbols = LOGW_GDB_HELPER;
    // WSL 1's ptrace breaks gdbserver's libthread_db; the helper has no threads, so nothing is lost without it.
    debug.commands = {"monitor set libthread-db-search-path /nonexistent"};
    gdb_test::Collector server{};
    REQUIRE(server.start(gdb_test::tcp_gdbserver_command(debug.program)));
    std::uint16_t port{0U};
    REQUIRE(logw::parse_listening_port(server.wait_for("Listening on port ", 10U), port));

    logw::GdbSession gdb{};
    std::string line{};
    REQUIRE(gdb.start(debug, line) == takt::Status::kOk);
    CHECK(line.find("--interpreter=mi2") != std::string::npos);
    CHECK(gdb.state() == logw::DebugState::kStarting);
    gdb.connect(port);

    // It runs to main (a temporary breakpoint) and stops there; the threads, frames and variables then come.
    CHECK(update_until(gdb, 30U, [&gdb]() {
        return (gdb.state() == logw::DebugState::kStopped) && (gdb.stop_frame().function == "main");
    }));
    CHECK(gdb.stop_text().find("breakpoint") == 0U);
    CHECK(update_until(gdb, 10U, [&gdb]() { return !gdb.frames().empty() && !gdb.threads().empty(); }));
    if (!gdb.frames().empty()) {
        CHECK(gdb.frames()[0U].function == "main");
        CHECK(gdb.frames()[0U].line > 0U);
    }
    CHECK(!gdb.thread_id().empty());

    // A breakpoint at the helper's line 8 (crash_here's return), by file and line; continue stops there.
    gdb.insert_breakpoint("gdb_crash_helper.cpp", 8U);
    CHECK(update_until(gdb, 10U, [&gdb]() { return gdb.breakpoints().size() == 1U; }));
    if (!gdb.breakpoints().empty()) {
        CHECK(gdb.breakpoints()[0U].line == 8U);
        CHECK(gdb.breakpoints()[0U].enabled);
    }
    gdb.continue_running();
    CHECK(update_until(gdb, 20U, [&gdb]() {
        return (gdb.state() == logw::DebugState::kStopped) &&
               (gdb.stop_frame().function.find("crash_here") != std::string::npos);
    }));
    CHECK(gdb.stop_frame().line == 8U);
    CHECK(update_until(gdb, 10U, [&gdb]() {
        for (const logw::DebugVariable& variable : gdb.variables()) {
            if ((variable.name == "pointer") && variable.argument && (variable.value == "0x0")) {
                return true;
            }
        }
        return false;
    }));

    // Continue: the crash. The logs get its line, marked as a crash.
    gdb.continue_running();
    CHECK(update_until(gdb, 20U, [&gdb]() {
        return (gdb.state() == logw::DebugState::kStopped) && (gdb.stop_text().find("SIGSEGV") != std::string::npos);
    }));
    bool crash{false};
    for (const logw::GdbSession::LogLine& log : gdb.take_log_lines()) {
        crash = crash || (log.crash && (log.text.find("SIGSEGV") != std::string::npos));
    }
    CHECK(crash);

    // A console command answers in the console's lines.
    gdb.console("print 6 * 7");
    CHECK(update_until(gdb, 10U, [&gdb]() {
        for (const std::string& text : gdb.console_lines()) {
            if (text.find("= 42") != std::string::npos) {
                return true;
            }
        }
        return false;
    }));

    gdb.stop();
    CHECK(gdb.state() == logw::DebugState::kEnded);
    CHECK(server.wait_end(10U));  // gdb ended the program on its way out; gdbserver --once then ends.
    static_cast<void>(server.stop());
#endif
}
