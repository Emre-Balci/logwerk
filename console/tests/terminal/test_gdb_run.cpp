// A debugging run on this machine, as DebugJob (gui/src/debug_job.cpp) makes one over SSH: gdbserver runs
// gdb_crash_helper (here on TCP: gdb_test::tcp_gdbserver_command()), gdb connects straight to the port it says
// (parse_listening_port(), gdb_run_script(), gdb_command_line()), and the lines are sorted (classify_gdbserver_line(),
// GdbLineReader). The tunnel, and gdbserver on its standard input and output, are the part left out
// (test_ssh_tunnel.cpp needs a server). Linux only; it returns at once when gdb or gdbserver is not installed.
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

#include "gdb_test_tools.hpp"
#include "logw/terminal/gdb.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/tail.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

using gdb_test::Collector;
using gdb_test::tools_installed;

TEST_CASE(gdb_run_catches_a_crash) {
#if defined(LOGW_GDB_HELPER)
    if (!tools_installed()) {
        return;
    }
    logw::DebugSettings debug{};
    debug.program = LOGW_GDB_HELPER;
    debug.symbols = LOGW_GDB_HELPER;
    // WSL 1's ptrace breaks gdbserver's libthread_db; the helper has no threads, so nothing is lost without it.
    debug.commands = {"monitor set libthread-db-search-path /nonexistent"};
    std::string field{};
    REQUIRE(logw::check_debug_settings(debug, field) == takt::Status::kOk);
    Collector server{};
    REQUIRE(server.start(gdb_test::tcp_gdbserver_command(debug.program)));
    const std::string listening{server.wait_for("Listening on port ", 10U)};
    std::uint16_t port{0U};
    REQUIRE(logw::parse_listening_port(listening, port));
    // gdb straight to gdbserver's port: DebugJob gives the tunnel's port here instead.
    const test::TempDirectory directory{};
    const std::string script{directory.path() + "/run.gdb"};
    const std::string text{logw::gdb_run_script(debug, port)};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the text as its bytes.
    const auto* const bytes{reinterpret_cast<const std::uint8_t*>(text.data())};
    REQUIRE(takt::is_ok(takt::write_file(script.c_str(), takt::Span<const std::uint8_t>{bytes, text.size()}, 0x180U)));
    std::string line{};
    REQUIRE(logw::gdb_command_line(debug, script, std::string_view{}, logw::Shell::kPosix, line) == takt::Status::kOk);
    Collector gdb{};
    REQUIRE(gdb.start(line));
    CHECK(gdb.wait_end(60U));
    CHECK(server.wait_end(10U));  // gdb ended the program on its way out; gdbserver --once then ends.
    // gdb's lines, sorted as DebugJob sorts them: the crash, then frames naming the helper's function.
    logw::GdbLineReader reader{};
    std::string stop{};
    bool frame{false};
    for (const std::string& gdb_line : gdb.lines()) {
        const logw::GdbLine kind{reader.read(gdb_line)};
        if ((kind == logw::GdbLine::kStop) && stop.empty()) {
            stop = gdb_line;
        }
        if ((kind == logw::GdbLine::kTrace) && (gdb_line.find("crash_here") != std::string::npos)) {
            frame = true;
        }
    }
    CHECK(stop.find("SIGSEGV") != std::string::npos);
    CHECK(frame);
    // gdbserver's own lines, and the program's output among them.
    bool created{false};
    bool program{false};
    for (const std::string& server_line : server.lines()) {
        const logw::GdbserverLine kind{logw::classify_gdbserver_line(server_line)};
        created = created ||
                  ((kind == logw::GdbserverLine::kInfo) && (server_line.find(" created; pid = ") != std::string::npos));
        program = program || ((kind == logw::GdbserverLine::kProgram) && (server_line == "WARN helper about to crash"));
    }
    CHECK(created);
    CHECK(program);
    static_cast<void>(gdb.stop());
    static_cast<void>(server.stop());
#endif
}
