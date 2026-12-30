// SshSession::open_tunnel(): a port on this machine carried through the SSH connection to one the server reaches.
// The round trip needs a server with gdbserver: it runs only when the environment variable LOGW_TEST_SSH is
// "<host>:<port>:<user>" of a server whose login works without a password (ssh-agent's keys), as in
// test_ssh_copy.cpp, and returns at once otherwise (or when that server has no gdbserver).
#if defined(_WIN32)
// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "logw/terminal/gdb.hpp"
#include "logw/terminal/ssh.hpp"
#include "logw/terminal/tail.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/protocol/text.hpp"
#include "test_framework.hpp"

namespace {

/// The value of the environment variable @p name, or "".
std::string environment(const char* const name) {
    std::string value{};
#if defined(_WIN32)
    char* text{nullptr};
    std::size_t length{0U};
    if ((::_dupenv_s(&text, &length, name) == 0) && (text != nullptr)) {
        value = text;
    }
    std::free(text);
#else
    const char* const text{std::getenv(name)};
    value = (text != nullptr) ? std::string{text} : std::string{};
#endif
    return value;
}

/// The server of LOGW_TEST_SSH, or false when it is not set.
bool test_server(logw::SshSettings& settings) {
    const std::string value{environment("LOGW_TEST_SSH")};
    const std::size_t first{value.find(':')};
    const std::size_t second{(first == std::string::npos) ? std::string::npos : value.find(':', first + 1U)};
    if (second == std::string::npos) {
        return false;
    }
    const std::string port{value.substr(first + 1U, second - first - 1U)};
    const takt::Result<std::uint16_t> number{
        takt::parse_unsigned<std::uint16_t>(takt::Span<const char>{port.data(), port.size()})};
    if (!number.has_value()) {
        return false;
    }
    settings.host = value.substr(0U, first);
    settings.port = number.value();
    settings.user = value.substr(second + 1U);
    return true;
}

#if defined(_WIN32)
using Socket = SOCKET;
const Socket kNoSocket{INVALID_SOCKET};
#else
using Socket = int;
constexpr Socket kNoSocket{-1};
#endif

/// The test's stand-in for gdb: a blocking TCP connection to this machine's 127.0.0.1:port, reads timing out.
class Client final {
public:
    Client() = default;
    ~Client() {
        close();
    }
    Client(const Client&) = delete;
    Client(Client&&) = delete;
    Client& operator=(const Client&) = delete;
    Client& operator=(Client&&) = delete;

    bool connect(const std::uint16_t port) {
        socket_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (socket_ == kNoSocket) {
            return false;
        }
#if defined(_WIN32)
        const DWORD timeout{10000U};
#else
        timeval timeout{};
        timeout.tv_sec = 10;
#endif
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the option's bytes.
        static_cast<void>(::setsockopt(socket_, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout),
                                       static_cast<socklen_t>(sizeof(timeout))));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): the generic address.
        return ::connect(socket_, reinterpret_cast<const sockaddr*>(&address),
                         static_cast<socklen_t>(sizeof(address))) == 0;
    }

    bool send(const std::string_view bytes) {
#if defined(_WIN32)
        const int sent{::send(socket_, bytes.data(), static_cast<int>(bytes.size()), 0)};
        return sent == static_cast<int>(bytes.size());
#else
        const ssize_t sent{::send(socket_, bytes.data(), bytes.size(), 0)};
        return sent == static_cast<ssize_t>(bytes.size());
#endif
    }

    /// Reads until a whole packet of gdb's remote protocol came ("$...#xx"), the connection ended, or 10 s passed
    /// without a byte. @return what came.
    std::string receive_packet() {
        std::string text{};
        // Bounded: at most 64 reads (a reply to "?" is one short packet).
        for (std::uint32_t round{0U}; round < 64U; ++round) {
            const std::size_t hash{text.find('#', text.find('$'))};
            if ((text.find('$') != std::string::npos) && (hash != std::string::npos) && (text.size() >= hash + 3U)) {
                break;
            }
            std::array<char, 512U> buffer{};
#if defined(_WIN32)
            const int got{::recv(socket_, buffer.data(), static_cast<int>(buffer.size()), 0)};
#else
            const ssize_t got{::recv(socket_, buffer.data(), buffer.size(), 0)};
#endif
            if (got <= 0) {
                break;
            }
            text.append(buffer.data(), static_cast<std::size_t>(got));
        }
        return text;
    }

    void close() {
        if (socket_ != kNoSocket) {
#if defined(_WIN32)
            static_cast<void>(::closesocket(socket_));
#else
            static_cast<void>(::close(socket_));
#endif
        }
        socket_ = kNoSocket;
    }

private:
    Socket socket_{kNoSocket};
};

/// What the reading thread found in the command's output.
struct Found final {
    logw::SshSession* session{nullptr};
    std::atomic<std::uint16_t> local_port{0U};
    std::atomic<bool> failed{false};
    std::mutex mutex{};
    std::vector<std::string> lines{};
};

void take_line(const std::string_view line, void* const context) noexcept {
    Found* const found{static_cast<Found*>(context)};
    {
        const std::lock_guard<std::mutex> lock{found->mutex};
        found->lines.emplace_back(line);
    }
    constexpr std::string_view kListening{"Listening on port "};
    if (line.substr(0U, kListening.size()) != kListening) {
        return;
    }
    const std::string_view digits{line.substr(kListening.size())};
    const takt::Result<std::uint16_t> port{
        takt::parse_unsigned<std::uint16_t>(takt::Span<const char>{digits.data(), digits.size()})};
    std::uint16_t local{0U};
    if (port.has_value() && takt::is_ok(found->session->open_tunnel("127.0.0.1", port.value(), local))) {
        found->local_port.store(local);
    } else {
        found->failed.store(true);
    }
}

/// With stdio_tunnel: gdbserver's "Remote debugging using stdio" opens the tunnel to its standard input and output.
void take_stdio_line(const std::string_view line, void* const context) noexcept {
    Found* const found{static_cast<Found*>(context)};
    {
        const std::lock_guard<std::mutex> lock{found->mutex};
        found->lines.emplace_back(line);
    }
    if (!logw::is_stdio_ready_line(line)) {
        return;
    }
    std::uint16_t local{0U};
    if (takt::is_ok(found->session->open_stdio_tunnel(local))) {
        found->local_port.store(local);
    } else {
        found->failed.store(true);
    }
}

/// A peer check that refuses the first connection and takes the next ones.
bool refuse_first(const std::uint16_t /*client_port*/, const std::uint16_t /*server_port*/,
                  void* const context) noexcept {
    std::atomic<std::uint32_t>* const asked{static_cast<std::atomic<std::uint32_t>*>(context)};
    return asked->fetch_add(1U) > 0U;
}

}  // namespace

TEST_CASE(ssh_stdio_tunnel_needs_a_stdio_command) {
    logw::SshSession session{};
    std::uint16_t port{7U};
    CHECK(session.open_stdio_tunnel(port) == takt::Status::kNotRunning);
    CHECK(port == 0U);
}

TEST_CASE(ssh_stdio_tunnel_reaches_gdbserver_only_through_the_checked_connection) {
    logw::SshSettings settings{};
    if (!test_server(settings)) {
        return;
    }
    // gdbserver on its standard input and output: nothing listens on the server.
    settings.command = "exec gdbserver --once - /bin/cat";
    settings.stdio_tunnel = true;
    logw::SshSession session{};
    std::atomic<std::uint32_t> asked{0U};
    session.set_tunnel_peer_check(&refuse_first, &asked);
    logw::HostKey key{};
    REQUIRE(session.connect(settings, key) == takt::Status::kOk);
    REQUIRE(key.check != logw::HostKeyCheck::kChanged);
    REQUIRE(session.run(settings, false) == takt::Status::kOk);
    std::uint16_t refused_port{0U};
    CHECK(session.open_tunnel("127.0.0.1", 2345U, refused_port) == takt::Status::kInvalidArgument);
    Found found{};
    found.session = &session;
    std::atomic<bool> stop{false};
    logw::LineSplitter splitter{};
    std::thread reader{[&]() noexcept {
        static_cast<void>(logw::read_session_lines(session, splitter, &take_stdio_line, &found, stop));
    }};
    // Bounded: at most 10 s for gdbserver to wait for gdb.
    for (std::uint32_t step{0U}; (step < 500U) && (found.local_port.load() == 0U) && !found.failed.load(); ++step) {
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
    const std::uint16_t local{found.local_port.load()};
    if (local == 0U) {
        stop.store(true);
        reader.join();
        CHECK(session.exit_status() == 127);  // Only a server without gdbserver may give no tunnel.
        session.close();
        return;
    }
    {
        // The first connection is refused by the check: closed at once, and the tunnel still listens.
        Client intruder{};
        REQUIRE(intruder.connect(local));
        for (std::uint32_t step{0U}; (step < 250U) && (session.refused_connections() == 0U); ++step) {
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
        }
        CHECK(session.refused_connections() == 1U);
        CHECK(session.tunnel_state() == logw::TunnelState::kListening);
    }
    {
        Client client{};
        REQUIRE(client.connect(local));
        REQUIRE(client.send("$?#3f"));
        const std::string reply{client.receive_packet()};
        CHECK((reply.find("$T05") != std::string::npos) || (reply.find("$S05") != std::string::npos));
        CHECK(session.tunnel_state() == logw::TunnelState::kOpen);
        CHECK(client.send("+$k#6b"));
        std::this_thread::sleep_for(std::chrono::milliseconds{500});
        client.close();
    }
    // Bounded: at most 10 s for gdbserver to end once gdb's side has gone (its input's end).
    bool ended{false};
    for (std::uint32_t step{0U}; (step < 500U) && !ended; ++step) {
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
        ended = (session.tunnel_state() == logw::TunnelState::kClosed);
    }
    stop.store(true);
    reader.join();
    CHECK(ended);
    session.close();
}

TEST_CASE(ssh_tunnel_needs_a_command) {
    logw::SshSession session{};
    std::uint16_t port{7U};
    CHECK(session.open_tunnel("127.0.0.1", 2345U, port) == takt::Status::kNotRunning);
    CHECK(port == 0U);
    CHECK(session.tunnel_state() == logw::TunnelState::kNone);
}

TEST_CASE(ssh_tunnel_reaches_gdbserver) {
    logw::SshSettings settings{};
    if (!test_server(settings)) {
        return;
    }
    // /bin/cat waits on its terminal for ever: a program that stays while the test talks to gdbserver.
    settings.command = "exec gdbserver --once 127.0.0.1:0 /bin/cat";
    logw::SshSession session{};
    logw::HostKey key{};
    REQUIRE(session.connect(settings, key) == takt::Status::kOk);
    REQUIRE(key.check != logw::HostKeyCheck::kChanged);
    REQUIRE(session.run(settings, false) == takt::Status::kOk);
    Found found{};
    found.session = &session;
    std::atomic<bool> stop{false};
    logw::LineSplitter splitter{};
    std::thread reader{
        [&]() noexcept { static_cast<void>(logw::read_session_lines(session, splitter, &take_line, &found, stop)); }};
    // Bounded: at most 10 s for gdbserver's port.
    for (std::uint32_t step{0U}; (step < 500U) && (found.local_port.load() == 0U) && !found.failed.load(); ++step) {
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
    const std::uint16_t local{found.local_port.load()};
    if (local == 0U) {
        stop.store(true);
        reader.join();
        // Only a server without gdbserver ("command not found": 127) may give no port: then nothing can be tried.
        CHECK(session.exit_status() == 127);
        session.close();
        return;
    }
    {
        Client client{};
        REQUIRE(client.connect(local));
        // "?": why the program stopped. gdbserver created it stopped at its first instruction: SIGTRAP (05).
        REQUIRE(client.send("$?#3f"));
        const std::string reply{client.receive_packet()};
        CHECK((reply.find("$T05") != std::string::npos) || (reply.find("$S05") != std::string::npos));
        CHECK(session.tunnel_state() == logw::TunnelState::kOpen);
        // Acknowledge, then "k": kill. gdbserver --once then ends, and so does the command.
        CHECK(client.send("+$k#6b"));
        std::this_thread::sleep_for(std::chrono::milliseconds{500});
        client.close();
    }
    // Bounded: at most 10 s for the command to end by itself, then it is stopped.
    for (std::uint32_t step{0U}; (step < 500U) && (session.tunnel_state() != logw::TunnelState::kClosed); ++step) {
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
    stop.store(true);
    reader.join();
    CHECK(session.tunnel_state() == logw::TunnelState::kClosed);
    session.close();
}
