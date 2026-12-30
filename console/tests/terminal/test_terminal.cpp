#include <chrono>
#include <string_view>

#include "logw/terminal/terminal.hpp"
#include "test_framework.hpp"

TEST_CASE(terminal_closed_behaviour) {
    logw::Terminal terminal{};
    CHECK(!terminal.is_open());
    CHECK(terminal.wait(std::chrono::milliseconds{0}) == logw::TerminalEvent::kQuit);
    CHECK(terminal.write(std::string_view{"x"}) == takt::Status::kNotRunning);
    CHECK(terminal.size().columns == logw::kFallbackSize.columns);
    CHECK(terminal.size().rows == logw::kFallbackSize.rows);
    terminal.close();  // Closing a closed terminal does nothing.
    CHECK(!terminal.is_open());
}

// Under ctest standard input and output are not a terminal, so open() refuses. Run by hand in a terminal, it
// opens: then check the open state briefly and close again (the screen flashes once).
TEST_CASE(terminal_open_where_possible) {
    logw::Terminal terminal{};
    const takt::Status status{terminal.open()};
    if (status == takt::Status::kOk) {
        CHECK(terminal.is_open());
        logw::Terminal second{};
        CHECK(second.open() == takt::Status::kAlreadyRunning);
        CHECK(terminal.size().columns > 0U);
        CHECK(terminal.write(std::string_view{"\x1b[1;1H"}) == takt::Status::kOk);
        static_cast<void>(terminal.wait(std::chrono::milliseconds{0}));
        terminal.close();
        CHECK(!terminal.is_open());
    } else {
        CHECK(status == takt::Status::kNotSupported);
        CHECK(!terminal.is_open());
    }
}

TEST_CASE(terminal_sequences) {
    CHECK(logw::kEnterSequence.find("\x1b[?1049h") != std::string_view::npos);
    CHECK(logw::kLeaveSequence.find("\x1b[?1049l") != std::string_view::npos);
    CHECK(logw::kLeaveSequence.find("\x1b[?25h") != std::string_view::npos);
}
