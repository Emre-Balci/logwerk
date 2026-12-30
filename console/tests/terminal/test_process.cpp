#if defined(_WIN32)
// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "logw/log/inbox.hpp"
#include "logw/log/line_format.hpp"
#include "logw/terminal/credentials.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/ssh.hpp"
#include "logw/terminal/tail.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"
#include "takt/protocol/text.hpp"
#include "test_framework.hpp"

namespace {

struct Line final {
    logw::Level level{logw::Level::kInfo};
    std::string text{};
};

void collect(const logw::InboxLine& line, void* const context) noexcept {
    static_cast<std::vector<Line>*>(context)->push_back(Line{line.level, std::string{line.text}});
}

/// Runs @p command to its end and returns its lines (read as tail reads a pipe) and its exit code.
std::vector<Line> run_command(const std::string_view command, std::int32_t& exit_code) {
    logw::LineInbox inbox{};
    std::vector<Line> lines{};
    if (!takt::is_ok(inbox.init(64U, 256U))) {
        return lines;
    }
    logw::ChildProcess child{};
    takt::File output{};
    if (!takt::is_ok(child.start(command, output))) {
        return lines;
    }
    logw::LineSplitter splitter{256U};
    const logw::LineFormat format{};
    const std::atomic<bool> stop{false};
    static_cast<void>(logw::read_stream(output, splitter, format, inbox, logw::TailOptions{}, stop));
    static_cast<void>(child.wait(std::chrono::milliseconds{10000}, exit_code));
    static_cast<void>(inbox.drain(&collect, &lines, 64U));
    return lines;
}

#if defined(_WIN32)
using Socket = SOCKET;
constexpr Socket kNoSocket{INVALID_SOCKET};
void close_test_socket(Socket& socket) {
    if (socket != kNoSocket) {
        static_cast<void>(::closesocket(socket));
    }
    socket = kNoSocket;
}
#else
using Socket = int;
constexpr Socket kNoSocket{-1};
void close_test_socket(Socket& socket) {
    if (socket != kNoSocket) {
        static_cast<void>(::close(socket));
    }
    socket = kNoSocket;
}
#endif

/// The port of @p socket's own end (getsockname()) or of its peer (getpeername()); 0 when it cannot be read.
std::uint16_t port_of(const Socket socket, const bool peer) {
    sockaddr_in address{};
    socklen_t length{static_cast<socklen_t>(sizeof(address))};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the socket calls take the generic sockaddr.
    auto* const generic{reinterpret_cast<sockaddr*>(&address)};
    const int got{peer ? ::getpeername(socket, generic, &length) : ::getsockname(socket, generic, &length)};
    return (got == 0) ? ntohs(address.sin_port) : std::uint16_t{0U};
}

/// A socket listening on 127.0.0.1 at a port the system picks.
Socket listen_here(std::uint16_t& port) {
    Socket listener{::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the socket calls take the generic sockaddr.
    const auto* const generic{reinterpret_cast<const sockaddr*>(&address)};
    if ((listener == kNoSocket) || (::bind(listener, generic, static_cast<socklen_t>(sizeof(address))) != 0) ||
        (::listen(listener, 4) != 0)) {
        close_test_socket(listener);
        return kNoSocket;
    }
    port = port_of(listener, false);
    return listener;
}

/// Accepts a connection on @p listener within @p seconds.
Socket accept_within(const Socket listener, const std::uint32_t seconds) {
#if defined(_WIN32)
    WSAPOLLFD entry{};
    entry.fd = listener;
    entry.events = POLLRDNORM;
    const bool ready{::WSAPoll(&entry, 1U, static_cast<INT>(seconds * 1000U)) > 0};
#else
    pollfd entry{};
    entry.fd = listener;
    entry.events = POLLIN;
    const bool ready{::poll(&entry, 1U, static_cast<int>(seconds * 1000U)) > 0};
#endif
    return ready ? ::accept(listener, nullptr, nullptr) : kNoSocket;
}

}  // namespace

TEST_CASE(process_owns_only_its_own_connections) {
#if defined(_WIN32)
    WSADATA data{};
    REQUIRE(::WSAStartup(MAKEWORD(2, 2), &data) == 0);
#elif !defined(__linux__)
    return;  // owns_connection() reads Linux's /proc.
#endif
    std::uint16_t server_port{0U};
    Socket listener{listen_here(server_port)};
    REQUIRE(listener != kNoSocket);
    const std::string port{std::to_string(server_port)};
#if defined(_WIN32)
    const std::string command{
        "powershell -NoProfile -NonInteractive -Command \"$c = New-Object "
        "Net.Sockets.TcpClient('127.0.0.1', " +
        port + "); Start-Sleep -Seconds 20\""};
#else
    const takt::Result<bool> bash{takt::file_exists("/bin/bash")};
    if (!bash.has_value() || !bash.value()) {
        close_test_socket(listener);
        return;  // The command connects through bash's /dev/tcp.
    }
    const std::string command{"exec bash -c 'exec 3<>/dev/tcp/127.0.0.1/" + port + "; sleep 20'"};
#endif
    logw::ChildProcess child{};
    takt::File output{};
    REQUIRE(child.start(command, output) == takt::Status::kOk);
    Socket from_child{accept_within(listener, 20U)};
    REQUIRE(from_child != kNoSocket);
    const std::uint16_t child_port{port_of(from_child, true)};
    CHECK(child_port != 0U);
    CHECK(child.owns_connection(child_port, server_port));

    // A connection of this program's own is not the command's, nor is a port no connection has.
    Socket mine{::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)};
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(server_port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the socket calls take the generic sockaddr.
    REQUIRE(::connect(mine, reinterpret_cast<const sockaddr*>(&address), static_cast<socklen_t>(sizeof(address))) == 0);
    Socket accepted_mine{accept_within(listener, 5U)};
    CHECK(!child.owns_connection(port_of(mine, false), server_port));
    CHECK(!child.owns_connection(static_cast<std::uint16_t>(child_port + 1U), server_port));

    child.terminate(true);
    std::int32_t code{0};
    static_cast<void>(child.wait(std::chrono::milliseconds{10000}, code));
    CHECK(!child.owns_connection(child_port, server_port));  // Nothing runs any more.
    close_test_socket(accepted_mine);
    close_test_socket(mine);
    close_test_socket(from_child);
    close_test_socket(listener);
}

TEST_CASE(process_rejects_bad_commands) {
    logw::ChildProcess child{};
    takt::File output{};
    CHECK(child.start(std::string_view{}, output) == takt::Status::kInvalidArgument);
    CHECK(child.start(std::string_view{"echo a\necho b"}, output) == takt::Status::kInvalidArgument);
    CHECK(child.start(std::string(logw::kMaxCommandBytes + 1U, 'x'), output) == takt::Status::kInvalidArgument);
    std::int32_t code{0};
    CHECK(child.wait(std::chrono::milliseconds{0}, code) == takt::Status::kNotRunning);
    CHECK(!child.started());
}

TEST_CASE(process_output_and_exit_code) {
    std::int32_t code{-1};
    const std::vector<Line> lines{run_command("echo hello", code)};
    REQUIRE(lines.size() == 1U);
    CHECK(lines[0].text == "hello");
    CHECK(code == 0);

    std::int32_t failed{-1};
    static_cast<void>(run_command("exit 3", failed));
    CHECK(failed == 3);
}

TEST_CASE(process_reads_what_is_written_to_its_input) {
    // sort (on Linux and Windows alike) reads its standard input to its end, then writes the lines sorted.
    logw::ChildProcess child{};
    takt::File output{};
    takt::File input{};
    REQUIRE(child.start("sort", output, input) == takt::Status::kOk);
    REQUIRE(input.is_open());
    constexpr std::string_view kLines{"pear\napple\n"};
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the text as its bytes.
    const auto* const bytes{reinterpret_cast<const std::uint8_t*>(kLines.data())};
    CHECK(input.write_all(takt::Span<const std::uint8_t>{bytes, kLines.size()}) == takt::Status::kOk);
    CHECK(input.close() == takt::Status::kOk);  // The end of its input: sort writes and ends.
    std::string text{};
    // Bounded: the output is a few bytes; at most 64 reads.
    for (std::uint32_t round{0U}; round < 64U; ++round) {
        std::array<std::uint8_t, 256U> buffer{};
        const takt::Result<std::size_t> got{output.read(takt::Span<std::uint8_t>{buffer.data(), buffer.size()})};
        if (!got.has_value() || (got.value() == 0U)) {
            break;
        }
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the bytes as text.
        text.append(reinterpret_cast<const char*>(buffer.data()), got.value());
    }
    std::int32_t code{-1};
    CHECK(child.wait(std::chrono::milliseconds{10000}, code) == takt::Status::kOk);
    CHECK(code == 0);
    // Windows' sort ends its lines with "\r\n".
    std::string lines{};
    for (const char character : text) {
        if (character != '\r') {
            lines.push_back(character);
        }
    }
    CHECK(lines == "apple\npear\n");
    // A second start with an open input is refused.
    takt::File other{};
    takt::File open_input{};
    REQUIRE(logw::ChildProcess{}.start("sort", other, open_input) == takt::Status::kOk);
    logw::ChildProcess refused{};
    takt::File third{};
    CHECK(refused.start("sort", third, open_input) == takt::Status::kInvalidArgument);
}

TEST_CASE(process_merges_standard_error_and_guesses_levels) {
    std::int32_t code{-1};
    const std::vector<Line> lines{run_command("echo ERROR: broken 1>&2", code)};
    REQUIRE(lines.size() == 1U);
    CHECK(lines[0].level == logw::Level::kError);
    CHECK(lines[0].text.find("ERROR: broken") == 0U);
}

TEST_CASE(process_terminate_ends_a_long_command) {
#if defined(_WIN32)
    const std::string_view command{"ping -n 60 127.0.0.1 >NUL"};
#else
    const std::string_view command{"sleep 60"};
#endif
    logw::ChildProcess child{};
    takt::File output{};
    REQUIRE(child.start(command, output) == takt::Status::kOk);
    CHECK(child.started());
    takt::File second_output{};
    CHECK(child.start(command, second_output) == takt::Status::kAlreadyRunning);
    const auto begin{std::chrono::steady_clock::now()};
    child.terminate();
    std::int32_t code{0};
    CHECK(child.wait(std::chrono::milliseconds{10000}, code) == takt::Status::kOk);
    CHECK((std::chrono::steady_clock::now() - begin) < std::chrono::seconds{8});
    CHECK(!child.started());
    CHECK(code != 0);
}

TEST_CASE(ssh_settings_are_checked) {
    logw::SshSettings settings{};
    settings.host = "example.org";
    settings.user = "me";
    settings.command = "tail -f /var/log/syslog";
    CHECK(logw::check_settings(settings) == takt::Status::kOk);
    logw::SshSettings bad{settings};
    bad.host = "";
    CHECK(logw::check_settings(bad) == takt::Status::kInvalidArgument);
    bad = settings;
    bad.host = "two words";
    CHECK(logw::check_settings(bad) == takt::Status::kInvalidArgument);
    bad = settings;
    bad.user = "";
    CHECK(logw::check_settings(bad) == takt::Status::kInvalidArgument);
    bad = settings;
    bad.port = 0U;
    CHECK(logw::check_settings(bad) == takt::Status::kInvalidArgument);
    bad = settings;
    bad.command = "a\nb";
    CHECK(logw::check_settings(bad) == takt::Status::kInvalidArgument);
    bad = settings;
    bad.password = std::string(logw::kMaxPasswordBytes + 1U, 'p');
    CHECK(logw::check_settings(bad) == takt::Status::kInvalidArgument);
}

TEST_CASE(ssh_clear_password_empties_it) {
    logw::SshSettings settings{};
    settings.password = "secret";
    logw::clear_password(settings);
    CHECK(settings.password.empty());
}

// Port 1 on this machine is closed: a refused (or unanswered) connection is reported, never a hang.
TEST_CASE(ssh_unreachable_server) {
    logw::SshSettings settings{};
    settings.host = "127.0.0.1";
    settings.port = 1U;
    settings.user = "nobody";
    settings.command = "true";
    logw::SshSession session{};
    logw::HostKey key{};
    const takt::Status status{session.connect(settings, key)};
    if (logw::ssh_supported()) {
        CHECK((status == takt::Status::kDisconnected) || (status == takt::Status::kTimeout));
    } else {
        CHECK(status == takt::Status::kNotSupported);
    }
    CHECK(session.run(settings, false) == takt::Status::kNotRunning);
}

namespace {

std::string environment(const char* const name) {
    std::string value{};
#if defined(_WIN32)
    char* found{nullptr};
    std::size_t length{0U};
    if ((::_dupenv_s(&found, &length, name) == 0) && (found != nullptr)) {
        value = found;
    }
    std::free(found);
#else
    const char* const found{std::getenv(name)};
    if (found != nullptr) {
        value = found;
    }
#endif
    return value;
}

}  // namespace

// A real server, only when one is given (build/tasks/ssh-test.sh starts a throw-away sshd on 127.0.0.1 with a
// temporary HOME and an ssh-agent holding a test key): LOGW_SSH_TEST_PORT and LOGW_SSH_TEST_USER.
TEST_CASE(ssh_runs_a_command_on_a_test_server) {
    const std::string port{environment("LOGW_SSH_TEST_PORT")};
    const std::string user{environment("LOGW_SSH_TEST_USER")};
    const takt::Result<std::uint16_t> port_number{
        takt::parse_unsigned<std::uint16_t>(takt::Span<const char>{port.data(), port.size()})};
    if (!port_number.has_value() || user.empty() || !logw::ssh_supported()) {
        return;
    }
    logw::SshSettings settings{};
    settings.host = "127.0.0.1";
    settings.port = port_number.value();
    settings.user = user;
    settings.command = "echo hello from ssh; echo ERROR: on stderr 1>&2; exit 3";

    logw::SshSession session{};
    logw::HostKey key{};
    REQUIRE(session.connect(settings, key) == takt::Status::kOk);
    CHECK(key.check == logw::HostKeyCheck::kUnknown);  // A fresh HOME: nothing known yet.
    CHECK(key.fingerprint.find("SHA256:") == 0U);
    if (environment("LOGW_SSH_TEST_LOGIN") == "no") {
        return;  // Only the handshake and the key (a machine without an ssh-agent holding the test key).
    }
    REQUIRE(session.run(settings, true) == takt::Status::kOk);

    logw::LineInbox inbox{};
    REQUIRE(inbox.init(64U, 256U) == takt::Status::kOk);
    logw::LineSplitter splitter{256U};
    const logw::LineFormat format{};
    const std::atomic<bool> stop{false};
    CHECK(logw::read_session(session, splitter, format, inbox, stop) == takt::Status::kOk);
    CHECK(session.exit_status() == 3);
    std::vector<Line> lines{};
    static_cast<void>(inbox.drain(&collect, &lines, 64U));
    REQUIRE(lines.size() == 2U);
    CHECK(lines[0].text == "hello from ssh");
    CHECK(lines[0].level == logw::Level::kInfo);
    CHECK(lines[1].text == "ERROR: on stderr");
    CHECK(lines[1].level == logw::Level::kError);
    session.close();

    // The key was remembered: the second connection knows it.
    logw::SshSession again{};
    logw::HostKey second{};
    REQUIRE(again.connect(settings, second) == takt::Status::kOk);
    CHECK(second.check == logw::HostKeyCheck::kKnown);
    CHECK(second.fingerprint == key.fingerprint);

    // A wrong password for a user the server only lets in by key is refused, not hung.
    logw::SshSettings wrong{settings};
    wrong.password = "not-the-password";
    CHECK(again.run(wrong, false) == takt::Status::kPermissionDenied);
}

TEST_CASE(credentials_accounts) {
    CHECK(logw::credential_account("me", "example.org", 22U) == "me@example.org:22");
    CHECK(logw::credential_account("root", "[::1]", 2222U) == "root@[::1]:2222");
    CHECK(logw::valid_credential_account("me@example.org:22"));
    CHECK(logw::valid_credential_account("root@[fe80::1%eth0]:22"));
    CHECK(!logw::valid_credential_account(""));
    CHECK(!logw::valid_credential_account("me@ex'ample:22"));
    CHECK(!logw::valid_credential_account("me@a b:22"));
    CHECK(!logw::valid_credential_account(std::string(331U, 'a')));
    CHECK(logw::save_password("bad'account", "x") == takt::Status::kInvalidArgument);
    std::string secret{"secret"};
    logw::wipe(secret);
    CHECK(secret.empty());
}

// The system's credential store, where there is one: a password saved, read back, replaced and forgotten under an
// account made for this test (removed again at the end).
TEST_CASE(credentials_round_trip) {
    if (!logw::credential_store_available()) {
        return;
    }
    const std::string account{"logwerk-test@127.0.0.1:1"};
    std::string password{};
    if (!takt::is_ok(logw::save_password(account, "first password"))) {
        return;  // A store that refuses (a locked or missing keyring on Linux): nothing to check here.
    }
    CHECK(logw::load_password(account, password) == takt::Status::kOk);
    CHECK(password == "first password");
    CHECK(logw::save_password(account, "second") == takt::Status::kOk);
    CHECK(logw::load_password(account, password) == takt::Status::kOk);
    CHECK(password == "second");
    CHECK(logw::forget_password(account) == takt::Status::kOk);
    CHECK(logw::load_password(account, password) == takt::Status::kNotFound);
    CHECK(password.empty());
    CHECK(logw::forget_password(account) == takt::Status::kOk);  // Forgetting twice is fine.
}

// Stopping over SSH ends the command on the server first (TERM to its process group), then the reading.
TEST_CASE(ssh_stop_ends_the_command_on_the_test_server) {
    const std::string port{environment("LOGW_SSH_TEST_PORT")};
    const std::string user{environment("LOGW_SSH_TEST_USER")};
    const takt::Result<std::uint16_t> port_number{
        takt::parse_unsigned<std::uint16_t>(takt::Span<const char>{port.data(), port.size()})};
    if (!port_number.has_value() || user.empty() || !logw::ssh_supported() ||
        (environment("LOGW_SSH_TEST_LOGIN") == "no")) {
        return;
    }
    logw::SshSettings settings{};
    settings.host = "127.0.0.1";
    settings.port = port_number.value();
    settings.user = user;
    // The shell waits for sleep: only a signal to the whole group ends both.
    settings.command = "echo started; sleep 61; echo not reached";

    logw::SshSession session{};
    logw::HostKey key{};
    REQUIRE(session.connect(settings, key) == takt::Status::kOk);
    REQUIRE(session.run(settings, false) == takt::Status::kOk);
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(64U, 256U) == takt::Status::kOk);
    logw::LineSplitter splitter{256U};
    const logw::LineFormat format{};
    std::atomic<bool> stop{false};
    std::thread stopper{[&stop]() {
        std::this_thread::sleep_for(std::chrono::milliseconds{1500});
        stop.store(true);
    }};
    const auto begin{std::chrono::steady_clock::now()};
    CHECK(logw::read_session(session, splitter, format, inbox, stop) == takt::Status::kOk);
    stopper.join();
    const auto took{std::chrono::steady_clock::now() - begin};
    // TERM ends it at once where the server obeys signals; a server that refuses them (OpenSSH before 9 for a root
    // login, as in the WSL test) gets KILL a grace later, then the terminal hung up a grace after that.
    CHECK(took < (std::chrono::milliseconds{2500} + (logw::kStopGrace * 2)));
    const logw::SshSession::StopResult result{session.stop_result()};
    CHECK((result == logw::SshSession::StopResult::kEnded) || (result == logw::SshSession::StopResult::kHungUp));
    if (result == logw::SshSession::StopResult::kEnded) {
        CHECK(session.exit_signal() == "TERM");
    }
    std::vector<Line> lines{};
    static_cast<void>(inbox.drain(&collect, &lines, 64U));
    REQUIRE(!lines.empty());
    CHECK(lines[0].text == "started");
    session.close();

    // Nothing of it is left on the server (a hang-up takes the server a moment).
    std::this_thread::sleep_for(std::chrono::milliseconds{500});
    logw::SshSettings check{settings};
    check.command = "pgrep -f 'sleep 6[1]' >/dev/null && echo still-running || echo gone";
    logw::SshSession checker{};
    REQUIRE(checker.connect(check, key) == takt::Status::kOk);
    REQUIRE(checker.run(check, false) == takt::Status::kOk);
    logw::LineInbox answers{};
    REQUIRE(answers.init(8U, 64U) == takt::Status::kOk);
    logw::LineSplitter answer_splitter{64U};
    const std::atomic<bool> no_stop{false};
    CHECK(logw::read_session(checker, answer_splitter, format, answers, no_stop) == takt::Status::kOk);
    std::vector<Line> answer{};
    static_cast<void>(answers.drain(&collect, &answer, 8U));
    REQUIRE(answer.size() == 1U);
    CHECK(answer[0].text == "gone");
}
