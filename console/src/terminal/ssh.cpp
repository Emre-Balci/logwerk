// SshSession over libssh2: see ssh.hpp. Built only when LOGW_HAS_SSH; ssh_none.cpp stands in for it otherwise.
// The socket calls differ between POSIX and Windows only in names, so they sit in #if blocks here.

#if defined(_WIN32)
// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#endif

#include <libssh2.h>
#include <libssh2_sftp.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "logw/terminal/credentials.hpp"
#include "logw/terminal/ssh.hpp"
#include "takt/file/file.hpp"

namespace logw {
namespace {

#if defined(_WIN32)
constexpr libssh2_socket_t kNoSocket{INVALID_SOCKET};
#else
constexpr libssh2_socket_t kNoSocket{-1};
#endif

/// libssh2 (and Winsock) are set up once per process; libssh2_init() is not thread-safe.
std::mutex g_init_mutex{};
bool g_initialised{false};

bool initialise() noexcept {
    const std::lock_guard<std::mutex> lock{g_init_mutex};
    if (!g_initialised) {
#if defined(_WIN32)
        WSADATA data{};
        const bool sockets{::WSAStartup(MAKEWORD(2, 2), &data) == 0};
#else
        const bool sockets{true};
#endif
        g_initialised = sockets && (::libssh2_init(0) == 0);
    }
    return g_initialised;
}

void close_socket(libssh2_socket_t& socket) noexcept {
    if (socket != kNoSocket) {
#if defined(_WIN32)
        static_cast<void>(::closesocket(socket));
#else
        static_cast<void>(::close(socket));
#endif
    }
    socket = kNoSocket;
}

void set_non_blocking(const libssh2_socket_t socket, const bool on) noexcept {
#if defined(_WIN32)
    u_long mode{on ? 1UL : 0UL};
    static_cast<void>(::ioctlsocket(socket, FIONBIO, &mode));
#else
    const int flags{::fcntl(socket, F_GETFL, 0)};  // NOLINT(cppcoreguidelines-pro-type-vararg): POSIX fcntl().
    if (flags >= 0) {
        const int changed{on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK)};
        static_cast<void>(::fcntl(socket, F_SETFL, changed));  // NOLINT(cppcoreguidelines-pro-type-vararg)
    }
#endif
}

/// Keeps @p socket from the programs this one starts (gdb, local commands): they must not hold the SSH connection or
/// the tunnel open, nor be able to use them.
void no_inherit(const libssh2_socket_t socket) noexcept {
#if defined(_WIN32)
    // Deviation (MISRA C++:2023 Rule 8.2.6): a Winsock socket is a kernel handle.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr)
    static_cast<void>(::SetHandleInformation(reinterpret_cast<HANDLE>(socket), HANDLE_FLAG_INHERIT, 0U));
#else
    static_cast<void>(::fcntl(socket, F_SETFD, FD_CLOEXEC));  // NOLINT(cppcoreguidelines-pro-type-vararg)
#endif
}

/// Sends small writes at once (no Nagle delay): a tunnel's protocol, gdb's, is many small requests and answers.
void set_no_delay(const libssh2_socket_t socket) noexcept {
    int on{1};
    // Deviation (MISRA C++:2023 Rule 8.2.5): setsockopt() takes the option's bytes as const char* on Windows.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    static_cast<void>(::setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on),
                                   static_cast<socklen_t>(sizeof(on))));
}

/// Whether the last socket call failed only because it would have blocked.
bool would_block() noexcept {
#if defined(_WIN32)
    return ::WSAGetLastError() == WSAEWOULDBLOCK;
#else
    const int error{errno};
    bool blocked{(error == EAGAIN) || (error == EINTR)};
#if EWOULDBLOCK != EAGAIN
    blocked = blocked || (error == EWOULDBLOCK);
#endif
    return blocked;
#endif
}

/// recv() and send() of at most @p size bytes on a non-blocking socket: the bytes moved, 0 at the end of the
/// connection (recv), or -1 (would_block() tells whether it is only for now).
std::int64_t receive_some(const libssh2_socket_t socket, char* const data, const std::size_t size) noexcept {
#if defined(_WIN32)
    const int length{static_cast<int>(std::min<std::size_t>(size, 0x7FFFFFFFU))};
    return static_cast<std::int64_t>(::recv(socket, data, length, 0));
#else
    const ssize_t got{::recv(socket, data, size, 0)};
    return got;
#endif
}

std::int64_t send_some(const libssh2_socket_t socket, const char* const data, const std::size_t size) noexcept {
#if defined(_WIN32)
    const int length{static_cast<int>(std::min<std::size_t>(size, 0x7FFFFFFFU))};
    return static_cast<std::int64_t>(::send(socket, data, length, 0));
#elif defined(MSG_NOSIGNAL)
    // MSG_NOSIGNAL: a connection gdb closed gives EPIPE here rather than SIGPIPE, which would end the program.
    const ssize_t sent{::send(socket, data, size, MSG_NOSIGNAL)};
    return sent;
#else
    const ssize_t sent{::send(socket, data, size, 0)};
    return sent;
#endif
}

/// A socket listening on 127.0.0.1 at a port the system picks, for one connection, without blocking.
/// @return kOk with @p listener and @p port; kSystemError.
takt::Status listen_on_loopback(libssh2_socket_t& listener, std::uint16_t& port) noexcept {
    listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listener == kNoSocket) {
        return takt::Status::kSystemError;
    }
    no_inherit(listener);
#if defined(_WIN32)
    // No other program may bind this port too (Windows lets one with SO_REUSEADDR otherwise) and take gdb's place.
    BOOL exclusive{TRUE};
    // Deviation (MISRA C++:2023 Rule 8.2.5): setsockopt() takes the option's bytes as const char* on Windows.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    static_cast<void>(::setsockopt(listener, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&exclusive),
                                   static_cast<int>(sizeof(exclusive))));
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = 0U;  // The system picks the port.
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t length{static_cast<socklen_t>(sizeof(address))};
    // Deviation (MISRA C++:2023 Rule 8.2.5): the socket calls take an IPv4 address as the generic sockaddr.
    // NOLINTBEGIN(cppcoreguidelines-pro-type-reinterpret-cast)
    const bool listening{(::bind(listener, reinterpret_cast<const sockaddr*>(&address), length) == 0) &&
                         (::listen(listener, 1) == 0) &&
                         (::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0)};
    // NOLINTEND(cppcoreguidelines-pro-type-reinterpret-cast)
    if (!listening || (ntohs(address.sin_port) == 0U)) {
        close_socket(listener);
        return takt::Status::kSystemError;
    }
    set_non_blocking(listener, true);
    port = ntohs(address.sin_port);
    return takt::Status::kOk;
}

/// Whether the last connect() of a non-blocking socket failed only because the connection is on its way.
bool connect_in_progress() noexcept {
#if defined(_WIN32)
    return ::WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return (errno == EINPROGRESS) || (errno == EINTR);  // After EINTR the connection also goes on.
#endif
}

/// Waits at most @p timeout until @p socket can be read (@p read) and/or written (@p write). A signal that wakes
/// the wait early (EINTR) does not end it: it waits again for the time left.
/// @return true if it can (or an error or a hang-up is pending), false on a timeout.
bool wait_socket(const libssh2_socket_t socket, const bool read, const bool write,
                 const std::chrono::milliseconds timeout) noexcept {
    const std::int64_t ms{(timeout.count() < 0) ? 0 : ((timeout.count() > 60000) ? 60000 : timeout.count())};
    const auto deadline{std::chrono::steady_clock::now() + std::chrono::milliseconds{ms}};
    // Bounded: each round either ends the wait or was cut short by a signal; at most 64 such rounds.
    for (std::uint32_t round{0U}; round < 64U; ++round) {
        const auto left{
            std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now())};
        const int wait_ms{static_cast<int>((left.count() < 0) ? 0 : left.count())};
#if defined(_WIN32)
        WSAPOLLFD entry{};
        entry.fd = socket;
        entry.events = static_cast<SHORT>((read ? POLLRDNORM : 0) | (write ? POLLWRNORM : 0));
        const int ready{::WSAPoll(&entry, 1U, wait_ms)};
        const bool interrupted{false};
#else
        pollfd entry{};
        entry.fd = socket;
        entry.events = static_cast<short>((read ? POLLIN : 0) | (write ? POLLOUT : 0));
        const int ready{::poll(&entry, 1U, wait_ms)};
        const bool interrupted{(ready < 0) && (errno == EINTR)};
#endif
        if (!interrupted) {
            return ready > 0;
        }
    }
    return false;
}

/// A timeout in milliseconds as the long that libssh2 takes (32 bits on Windows).
long as_long_ms(const std::chrono::milliseconds timeout) noexcept {
#if defined(_WIN32)
    return static_cast<long>(timeout.count());
#else
    return timeout.count();
#endif
}

/// Connects to @p host:@p port within @p timeout. @return the status and, on kOk, the connected socket.
takt::Status connect_tcp(const std::string& host, const std::uint16_t port, const std::chrono::milliseconds timeout,
                         libssh2_socket_t& connected) noexcept {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* found{nullptr};
    const std::string service{std::to_string(port)};
    if ((::getaddrinfo(host.c_str(), service.c_str(), &hints, &found) != 0) || (found == nullptr)) {
        return takt::Status::kNotFound;
    }
    takt::Status status{takt::Status::kDisconnected};
    connected = kNoSocket;
    // Bounded: getaddrinfo()'s list is finite; at most 16 addresses are tried.
    std::uint32_t tried{0U};
    for (const addrinfo* address{found}; (address != nullptr) && (connected == kNoSocket) && (tried < 16U);
         address = address->ai_next) {
        ++tried;
        libssh2_socket_t socket{::socket(address->ai_family, address->ai_socktype, address->ai_protocol)};
        if (socket == kNoSocket) {
            continue;
        }
        no_inherit(socket);
        set_non_blocking(socket, true);
        const int started{::connect(socket, address->ai_addr, static_cast<socklen_t>(address->ai_addrlen))};
        if ((started != 0) && !connect_in_progress()) {
            // Refused or unreachable at once (no route, no IPv6 here): the next address is tried.
            status = takt::Status::kDisconnected;
            close_socket(socket);
            continue;
        }
        if (!wait_socket(socket, false, true, timeout)) {
            status = takt::Status::kTimeout;
            close_socket(socket);
            continue;
        }
        int error{0};
        socklen_t length{sizeof(error)};
        // Deviation (MISRA C++:2023 Rule 8.2.5): getsockopt() takes the option's bytes as char* on Windows.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        static_cast<void>(::getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &length));
        if (error != 0) {
            status = takt::Status::kDisconnected;
            close_socket(socket);
            continue;
        }
        set_non_blocking(socket, false);
        set_no_delay(socket);
        connected = socket;
        status = takt::Status::kOk;
    }
    ::freeaddrinfo(found);
    return status;
}

/// libssh2's error as a Status.
takt::Status status_of(const int error) noexcept {
    takt::Status status{takt::Status::kSystemError};
    if (error == LIBSSH2_ERROR_TIMEOUT) {
        status = takt::Status::kTimeout;
    } else if ((error == LIBSSH2_ERROR_SOCKET_DISCONNECT) || (error == LIBSSH2_ERROR_SOCKET_RECV) ||
               (error == LIBSSH2_ERROR_SOCKET_SEND) || (error == LIBSSH2_ERROR_CHANNEL_CLOSED)) {
        status = takt::Status::kDisconnected;
    } else if ((error == LIBSSH2_ERROR_AUTHENTICATION_FAILED) || (error == LIBSSH2_ERROR_PUBLICKEY_UNVERIFIED)) {
        status = takt::Status::kPermissionDenied;
    } else {
        // Anything else: the handshake or the protocol failed.
    }
    return status;
}

std::string base64_without_padding(const unsigned char* const data, const std::size_t size) noexcept {
    constexpr std::string_view kDigits{"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"};
    std::string text{};
    std::uint32_t buffer{0U};
    std::uint32_t bits{0U};
    for (std::size_t i{0U}; i < size; ++i) {
        buffer = (buffer << 8U) | data[i];
        bits += 8U;
        while (bits >= 6U) {
            bits -= 6U;
            text.push_back(kDigits[(buffer >> bits) & 0x3FU]);
        }
    }
    if (bits > 0U) {
        text.push_back(kDigits[(buffer << (6U - bits)) & 0x3FU]);
    }
    return text;
}

struct KeyType final {
    int libssh2_type;
    const char* name;
    int known_host_type;
};

constexpr std::array<KeyType, 6U> kKeyTypes{{
    {LIBSSH2_HOSTKEY_TYPE_RSA, "ssh-rsa", LIBSSH2_KNOWNHOST_KEY_SSHRSA},
    {LIBSSH2_HOSTKEY_TYPE_DSS, "ssh-dss", LIBSSH2_KNOWNHOST_KEY_SSHDSS},
    {LIBSSH2_HOSTKEY_TYPE_ECDSA_256, "ecdsa-sha2-nistp256", LIBSSH2_KNOWNHOST_KEY_ECDSA_256},
    {LIBSSH2_HOSTKEY_TYPE_ECDSA_384, "ecdsa-sha2-nistp384", LIBSSH2_KNOWNHOST_KEY_ECDSA_384},
    {LIBSSH2_HOSTKEY_TYPE_ECDSA_521, "ecdsa-sha2-nistp521", LIBSSH2_KNOWNHOST_KEY_ECDSA_521},
    {LIBSSH2_HOSTKEY_TYPE_ED25519, "ssh-ed25519", LIBSSH2_KNOWNHOST_KEY_ED25519},
}};

const KeyType* key_type_of(const int type) noexcept {
    const KeyType* result{nullptr};
    for (const KeyType& candidate : kKeyTypes) {
        if (candidate.libssh2_type == type) {
            result = &candidate;
        }
    }
    return result;
}

/// OpenSSH's known_hosts file of the user: ~/.ssh/known_hosts, or %USERPROFILE%\.ssh\known_hosts.
std::string known_hosts_path() noexcept {
#if defined(_WIN32)
    const char* const variable{"USERPROFILE"};
#else
    const char* const variable{"HOME"};
#endif
    std::string home{};
#if defined(_WIN32)
    char* value{nullptr};
    std::size_t length{0U};
    if ((::_dupenv_s(&value, &length, variable) == 0) && (value != nullptr)) {
        home = value;
    }
    std::free(value);
#else
    const char* const value{std::getenv(variable)};
    if (value != nullptr) {
        home = value;
    }
#endif
    return home.empty() ? std::string{} : (home + "/.ssh/known_hosts");
}

/// The name known_hosts uses: "host" for port 22, "[host]:port" otherwise (OpenSSH's form).
std::string known_host_name(const std::string& host, const std::uint16_t port) noexcept {
    return (port == 22U) ? host : ("[" + host + "]:" + std::to_string(port));
}

/// The known_hosts key type of a host key method of libssh2 (libssh2_session_supported_algs()); 0 for a
/// certificate method or a name not listed, which are never moved forward.
int known_host_type_of_method(const std::string_view method) noexcept {
    struct Method final {
        std::string_view name;
        int known_host_type;
    };
    constexpr std::array<Method, 8U> kMethods{{
        {"ecdsa-sha2-nistp256", LIBSSH2_KNOWNHOST_KEY_ECDSA_256},
        {"ecdsa-sha2-nistp384", LIBSSH2_KNOWNHOST_KEY_ECDSA_384},
        {"ecdsa-sha2-nistp521", LIBSSH2_KNOWNHOST_KEY_ECDSA_521},
        {"ssh-ed25519", LIBSSH2_KNOWNHOST_KEY_ED25519},
        {"rsa-sha2-512", LIBSSH2_KNOWNHOST_KEY_SSHRSA},
        {"rsa-sha2-256", LIBSSH2_KNOWNHOST_KEY_SSHRSA},
        {"ssh-rsa", LIBSSH2_KNOWNHOST_KEY_SSHRSA},
        {"ssh-dss", LIBSSH2_KNOWNHOST_KEY_SSHDSS},
    }};
    int result{0};
    for (const Method& candidate : kMethods) {
        if (candidate.name == method) {
            result = candidate.known_host_type;
        }
    }
    return result;
}

/// Whether @p known has a key of @p known_host_type for host:port (plain or hashed names, as checkp() matches
/// them). It asks with a key no real host has: a host with a key of that type then reports a mismatch.
bool has_known_key_of_type(LIBSSH2_KNOWNHOSTS* const known, const std::string& host, const std::uint16_t port,
                           const int known_host_type) noexcept {
    constexpr std::array<char, 1U> kNoRealKey{{'\0'}};
    const int found{::libssh2_knownhost_checkp(
        known, host.c_str(), static_cast<int>(port), kNoRealKey.data(), kNoRealKey.size(),
        LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_RAW | known_host_type, nullptr)};
    return found == LIBSSH2_KNOWNHOST_CHECK_MISMATCH;
}

/// Whether known_hosts has host:port with a key of any type but @p known_host_type.
bool known_with_other_type(LIBSSH2_KNOWNHOSTS* const known, const std::string& host, const std::uint16_t port,
                           const int known_host_type) noexcept {
    bool found{false};
    for (const KeyType& candidate : kKeyTypes) {
        if ((candidate.known_host_type != known_host_type) &&
            has_known_key_of_type(known, host, port, candidate.known_host_type)) {
            found = true;
        }
    }
    return found;
}

/// Before the handshake: the host key methods whose key type known_hosts already has for host:port go first, as
/// OpenSSH orders them, so that a server with several host keys shows the one the user accepted before (e.g. with
/// OpenSSH) instead of another type, which would look unknown. The other methods follow in libssh2's order.
void prefer_known_key_types(LIBSSH2_SESSION* const session, LIBSSH2_KNOWNHOSTS* const known, const std::string& host,
                            const std::uint16_t port) noexcept {
    const char** methods{nullptr};
    const int count{::libssh2_session_supported_algs(session, LIBSSH2_METHOD_HOSTKEY, &methods)};
    if ((count <= 0) || (methods == nullptr)) {
        return;
    }
    std::string first{};
    std::string rest{};
    // Bounded: libssh2's list of host key methods (about twenty), at most 64 looked at.
    for (int i{0}; (i < count) && (i < 64); ++i) {
        const std::string_view method{(methods[i] != nullptr) ? std::string_view{methods[i]} : std::string_view{}};
        if (!method.empty()) {
            const int type{known_host_type_of_method(method)};
            std::string& list{((type != 0) && has_known_key_of_type(known, host, port, type)) ? first : rest};
            if (!list.empty()) {
                list.push_back(',');
            }
            list.append(method);
        }
    }
    ::libssh2_free(session, static_cast<void*>(methods));  // The array only: its names are libssh2's.
    if (!first.empty()) {
        const std::string order{rest.empty() ? first : (first + "," + rest)};
        // A failure keeps libssh2's own order.
        static_cast<void>(::libssh2_session_method_pref(session, LIBSSH2_METHOD_HOSTKEY, order.c_str()));
    }
}

/// The largest known_hosts file read; a larger one is read up to this size (OpenSSH's own files are far smaller).
constexpr std::uint64_t kMaxKnownHostsBytes{4U * 1024U * 1024U};

/// Reads known_hosts at @p path into @p known one line at a time, so that a line libssh2 cannot parse (a marker
/// such as "@cert-authority" or "@revoked", an unknown key type, a damaged line) is skipped instead of ending the
/// reading, as libssh2_knownhost_readfile() would: every host after it is still known, and a changed key is still
/// told from an unknown one. A missing file is no host known. Bounded by the file's size (kMaxKnownHostsBytes).
void read_known_hosts(LIBSSH2_KNOWNHOSTS* const known, const std::string& path) noexcept {
    takt::File file{};
    takt::FileOptions options{};
    options.access = takt::FileAccess::kReadOnly;
    options.creation = takt::FileCreation::kOpenExisting;
    if (!takt::is_ok(file.open(path.c_str(), options))) {
        return;
    }
    const takt::Result<std::uint64_t> size{file.size()};
    if (!size.has_value() || (size.value() == 0U)) {
        static_cast<void>(file.close());
        return;
    }
    std::string text(static_cast<std::size_t>(std::min(size.value(), kMaxKnownHostsBytes)), '\0');
    // Deviation (MISRA C++:2023 Rule 8.2.5): the file's bytes are read into the text.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    auto* const bytes{reinterpret_cast<std::uint8_t*>(text.data())};
    const takt::Result<std::size_t> got{file.read_at(takt::Span<std::uint8_t>{bytes, text.size()}, 0U)};
    static_cast<void>(file.close());
    if (!got.has_value()) {
        return;
    }
    text.resize(got.value());
    std::size_t start{0U};
    std::string line{};
    // Bounded: each round moves past one line of the text.
    while (start < text.size()) {
        std::size_t end{text.find('\n', start)};
        if (end == std::string::npos) {
            end = text.size();
        }
        std::size_t length{end - start};
        if ((length > 0U) && (text[start + length - 1U] == '\r')) {
            --length;
        }
        const char first{(length > 0U) ? text[start] : '\0'};
        if ((length > 0U) && (first != '#') && (first != '@')) {
            // Its own string, ended by '\0': libssh2_knownhost_readline() looks at the byte after the length it is
            // given, and when that is a '\n' (the next byte of the file) it drops the key's last character, so that
            // a known host's key would no longer match (it would look changed, and be refused).
            line.assign(text, start, length);
            // A line it cannot parse returns an error: skipped.
            static_cast<void>(
                ::libssh2_knownhost_readline(known, line.c_str(), line.size(), LIBSSH2_KNOWNHOST_FILE_OPENSSH));
        }
        start = end + 1U;
    }
}

/// Appends @p line (one known_hosts line ending in '\n') to the file at @p path, creating it if needed, after a
/// '\n' if the file does not end with one. Appending, unlike libssh2_knownhost_writefile(), keeps the lines libssh2
/// does not read back exactly (comments, several names on one line, markers, lines after one it cannot parse).
void append_known_host_line(const std::string& path, const std::string_view line) noexcept {
    takt::File file{};
    takt::FileOptions options{};
    options.access = takt::FileAccess::kReadWrite;
    options.creation = takt::FileCreation::kCreateOrOpen;
    options.append = true;
    if (!takt::is_ok(file.open(path.c_str(), options))) {
        return;
    }
    const takt::Result<std::uint64_t> size{file.size()};
    bool ends_in_newline{true};
    if (size.has_value() && (size.value() > 0U)) {
        std::array<std::uint8_t, 1U> last{{0U}};
        const takt::Result<std::size_t> read{
            file.read_at(takt::Span<std::uint8_t>{last.data(), last.size()}, size.value() - 1U)};
        ends_in_newline = read.has_value() && (read.value() == 1U) && (last[0] == static_cast<std::uint8_t>('\n'));
    }
    std::string text{};
    if (!ends_in_newline) {
        text.push_back('\n');
    }
    text.append(line);
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text is written as its bytes.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto* const bytes{reinterpret_cast<const std::uint8_t*>(text.data())};
    static_cast<void>(file.write_all(takt::Span<const std::uint8_t>{bytes, text.size()}));
    static_cast<void>(file.close());
}

/// Whether a keyboard-interactive prompt asks for the password: it says "password" (any case) and does not echo
/// the answer. A one-time code, a second factor or a question ("Verification code:", "Token:") is not answered with
/// the password, which would hand it to whatever asks.
bool asks_for_password(const LIBSSH2_USERAUTH_KBDINT_PROMPT& prompt) noexcept {
    constexpr std::string_view kWord{"password"};
    if ((prompt.text == nullptr) || (prompt.echo != 0U) || (prompt.length < kWord.size())) {
        return false;
    }
    const std::size_t length{std::min<std::size_t>(prompt.length, 1024U)};
    bool found{false};
    // Bounded: at most 1024 bytes of the prompt, each compared with the 8 letters of the word.
    for (std::size_t start{0U}; (start + kWord.size() <= length) && !found; ++start) {
        bool same{true};
        for (std::size_t i{0U}; (i < kWord.size()) && same; ++i) {
            const auto byte{static_cast<char>(prompt.text[start + i])};
            const char lower{((byte >= 'A') && (byte <= 'Z')) ? static_cast<char>(byte - 'A' + 'a') : byte};
            same = (lower == kWord[i]);
        }
        found = same;
    }
    return found;
}

/// keyboard-interactive: the prompts that ask for the password (asks_for_password()) are answered with it, the
/// others with nothing, so the login fails rather than the password going to another question (libssh2 frees the
/// answers with free()).
void answer_prompts(const char* /*name*/, const int /*name_length*/, const char* /*instruction*/,
                    const int /*instruction_length*/, const int count, const LIBSSH2_USERAUTH_KBDINT_PROMPT* prompts,
                    LIBSSH2_USERAUTH_KBDINT_RESPONSE* responses, void** abstract) noexcept {
    const std::string* const password{(abstract != nullptr) ? static_cast<const std::string*>(*abstract) : nullptr};
    for (int i{0}; (i < count) && (i < 8) && (password != nullptr) && (prompts != nullptr); ++i) {
        if (!asks_for_password(prompts[i])) {
            continue;  // libssh2 sends an empty answer for it.
        }
        // libssh2 frees it with free().
        // NOLINTNEXTLINE(cppcoreguidelines-no-malloc, cppcoreguidelines-owning-memory, hicpp-no-malloc)
        char* const copy{static_cast<char*>(std::malloc(password->size() + 1U))};
        if (copy != nullptr) {
            std::memcpy(copy, password->data(), password->size());
            copy[password->size()] = '\0';
            responses[i].text = copy;
            responses[i].length = static_cast<unsigned int>(password->size());
        }
    }
}

}  // namespace

struct SshSession::State final {
    libssh2_socket_t socket{kNoSocket};
    LIBSSH2_SESSION* session{nullptr};
    LIBSSH2_CHANNEL* channel{nullptr};
    LIBSSH2_SFTP* sftp{nullptr};  // open_sftp()'s, for list_folder().
    LIBSSH2_KNOWNHOSTS* known{nullptr};
    std::string known_path{};
    std::string host{};
    std::uint16_t port{22U};
    HostKeyCheck check{HostKeyCheck::kUnknown};
    std::string password{};  // Only during run(), for keyboard-interactive; cleared afterwards.
    std::int32_t exit_status{-1};
    std::string exit_signal{};
    bool ended{false};
    bool channel_closed{false};
    bool has_terminal{false};  // The server granted a pseudo-terminal for the command.
    // After stop(): 0 nothing sent yet, 1 TERM sent, 2 KILL sent; when the step was taken.
    std::uint32_t stop_step{0U};
    std::chrono::steady_clock::time_point step_time{};
    SshSession::StopResult stop_result{SshSession::StopResult::kNotStopped};
    // The tunnel (open_tunnel()), moved by read(): this machine's listening socket, then the connection it took, the
    // channel to the server's port, and a buffer each way.
    struct Buffer final {
        std::array<char, kTunnelBufferBytes> bytes{};
        std::size_t size{0U};  // Bytes held.
        std::size_t sent{0U};  // Of them, already passed on.
        [[nodiscard]] bool empty() const noexcept {
            return sent >= size;
        }
    };
    struct Buffers final {
        Buffer to_server{};  // From the connection here, for the channel.
        Buffer to_client{};  // From the channel, for the connection here.
    };
    libssh2_socket_t listener{kNoSocket};
    libssh2_socket_t client{kNoSocket};
    LIBSSH2_CHANNEL* tunnel{nullptr};
    std::unique_ptr<Buffers> buffers{};
    std::string tunnel_host{};
    std::uint16_t tunnel_port{0U};
    std::uint16_t tunnel_local_port{0U};
    bool tunnel_used{false};   // This run() has had its tunnel.
    bool stdio{false};         // run() had SshSettings::stdio_tunnel: the command's input and output are the tunnel's.
    bool client_ended{false};  // The connection here was closed.
    bool server_ended{false};  // The channel reached its end of file.
};

bool ssh_supported() noexcept {
    return true;
}

HostKeyCheck known_host_check(const std::string& path, const std::string& host, const std::uint16_t port,
                              const std::string_view key_type, const std::string& key) noexcept {
    const int type{known_host_type_of_method(key_type)};
    if ((type == 0) || !initialise()) {
        return HostKeyCheck::kUnknown;
    }
    LIBSSH2_SESSION* const session{::libssh2_session_init()};
    LIBSSH2_KNOWNHOSTS* const known{(session != nullptr) ? ::libssh2_knownhost_init(session) : nullptr};
    HostKeyCheck check{HostKeyCheck::kUnknown};
    if (known != nullptr) {
        read_known_hosts(known, path);
        const int found{
            ::libssh2_knownhost_checkp(known, host.c_str(), static_cast<int>(port), key.c_str(), key.size(),
                                       LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_BASE64 | type, nullptr)};
        if (found == LIBSSH2_KNOWNHOST_CHECK_MATCH) {
            check = HostKeyCheck::kKnown;
        } else if (found == LIBSSH2_KNOWNHOST_CHECK_MISMATCH) {
            check = HostKeyCheck::kChanged;
        } else {
            // Not found, or failed: unknown.
        }
        ::libssh2_knownhost_free(known);
    }
    if (session != nullptr) {
        static_cast<void>(::libssh2_session_free(session));
    }
    return check;
}

std::string_view ssh_library_version() noexcept {
    const char* const version{::libssh2_version(0)};
    return (version != nullptr) ? std::string_view{version} : std::string_view{};
}

std::string_view ssh_crypto_library() noexcept {
    std::string_view name{};
    switch (::libssh2_crypto_engine()) {
        case libssh2_openssl:
            name = "OpenSSL";
            break;
        case libssh2_gcrypt:
            name = "libgcrypt";
            break;
        case libssh2_mbedtls:
            name = "mbedTLS";
            break;
        case libssh2_wincng:
            name = "Windows CNG";
            break;
        case libssh2_os400qc3:
            name = "OS/400";
            break;
        case libssh2_no_crypto:
        default:
            break;
    }
    return name;
}

SshSession::SshSession() noexcept : state_{new (std::nothrow) State{}} {}

SshSession::~SshSession() {
    close();
}

takt::Status SshSession::connect(const SshSettings& settings, HostKey& key) noexcept {
    close();
    if ((state_ == nullptr) || !initialise()) {
        return takt::Status::kSystemError;
    }
    // The login's fields only: the command is run()'s (send_file() has none).
    takt::Status status{check_login(settings)};
    State& state{*state_};
    stop_.store(false);
    state.tunnel_used = false;
    state.stdio = false;
    tunnel_state_.store(static_cast<std::uint8_t>(TunnelState::kNone));
    refused_connections_.store(0U);
    if (takt::is_ok(status)) {
        state.host = settings.host;
        state.port = settings.port;
        status = connect_tcp(settings.host, settings.port, kSshTimeout, state.socket);
    }
    if (takt::is_ok(status)) {
        // The abstract pointer is what the keyboard-interactive callback receives: the password during run().
        state.session = ::libssh2_session_init_ex(nullptr, nullptr, nullptr, &state.password);
        status = (state.session == nullptr) ? takt::Status::kSystemError : takt::Status::kOk;
    }
    if (takt::is_ok(status)) {
        // known_hosts is read before the handshake, so that the host key types it has for this host go first.
        state.known = ::libssh2_knownhost_init(state.session);
        state.known_path = known_hosts_path();
        if ((state.known != nullptr) && !state.known_path.empty()) {
            // A missing file is not an error: no host is known yet. A line it cannot parse is skipped.
            read_known_hosts(state.known, state.known_path);
            prefer_known_key_types(state.session, state.known, settings.host, settings.port);
        }
        ::libssh2_session_set_blocking(state.session, 1);
        ::libssh2_session_set_timeout(state.session, as_long_ms(kSshTimeout));
        const int handshake{::libssh2_session_handshake(state.session, state.socket)};
        status = (handshake == 0) ? takt::Status::kOk : status_of(handshake);
        if ((handshake == LIBSSH2_ERROR_KEX_FAILURE) || (handshake == LIBSSH2_ERROR_METHOD_NOT_SUPPORTED) ||
            (handshake == LIBSSH2_ERROR_HOSTKEY_INIT)) {
            // No key exchange, host key or cipher in common: e.g. an Ed25519-only server and the Windows build
            // (libssh2's CNG backend has no Ed25519).
            status = takt::Status::kNotSupported;
        } else if ((handshake != 0) && (status == takt::Status::kPermissionDenied)) {
            status = takt::Status::kSystemError;
        } else {
            // Done, or timed out, or disconnected.
        }
    }
    if (takt::is_ok(status)) {
        std::size_t length{0U};
        int type{0};
        const char* const raw{::libssh2_session_hostkey(state.session, &length, &type)};
        const KeyType* const known_type{key_type_of(type)};
        // Deviation (MISRA C++:2023 Rule 8.2.5): libssh2 returns the hash as bytes typed as char.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        const auto* const hash{
            reinterpret_cast<const unsigned char*>(::libssh2_hostkey_hash(state.session, LIBSSH2_HOSTKEY_HASH_SHA256))};
        if ((raw == nullptr) || (known_type == nullptr) || (hash == nullptr)) {
            status = takt::Status::kNotSupported;
        } else {
            key.type = known_type->name;
            key.fingerprint = "SHA256:" + base64_without_padding(hash, 32U);
            // Only keys of the same type are compared, as OpenSSH does: a host known by its ECDSA key that shows
            // its RSA key is not known by that key (kUnknown), rather than changed. A different key of the same
            // type is kChanged.
            libssh2_knownhost* entry{nullptr};
            const int found{
                (state.known == nullptr)
                    ? LIBSSH2_KNOWNHOST_CHECK_NOTFOUND
                    : ::libssh2_knownhost_checkp(
                          state.known, settings.host.c_str(), static_cast<int>(settings.port), raw, length,
                          LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_RAW | known_type->known_host_type,
                          &entry)};
            if (found == LIBSSH2_KNOWNHOST_CHECK_MATCH) {
                state.check = HostKeyCheck::kKnown;
            } else if (found == LIBSSH2_KNOWNHOST_CHECK_MISMATCH) {
                state.check = HostKeyCheck::kChanged;
            } else {
                state.check = HostKeyCheck::kUnknown;
            }
            key.check = state.check;
            key.other_type_known =
                (state.check == HostKeyCheck::kUnknown) && (state.known != nullptr) &&
                known_with_other_type(state.known, settings.host, settings.port, known_type->known_host_type);
        }
    }
    if (!takt::is_ok(status)) {
        close();
    }
    return status;
}

takt::Status SshSession::log_in(const SshSettings& settings, const bool remember_host) noexcept {
    if ((state_ == nullptr) || (state_->session == nullptr)) {
        return takt::Status::kNotRunning;
    }
    State& state{*state_};
    if (state.check == HostKeyCheck::kChanged) {
        close();
        return takt::Status::kPermissionDenied;
    }
    takt::Status status{check_login(settings)};
    if (takt::is_ok(status) && remember_host && (state.check == HostKeyCheck::kUnknown) && (state.known != nullptr) &&
        !state.known_path.empty()) {
        std::size_t length{0U};
        int type{0};
        const char* const raw{::libssh2_session_hostkey(state.session, &length, &type)};
        const KeyType* const known_type{key_type_of(type)};
        if ((raw != nullptr) && (known_type != nullptr)) {
            const std::string name{known_host_name(settings.host, settings.port)};
            libssh2_knownhost* added{nullptr};
            std::array<char, 16384U> line{};
            std::size_t line_length{0U};
            if ((::libssh2_knownhost_addc(
                     state.known, name.c_str(), nullptr, raw, length, nullptr, 0U,
                     LIBSSH2_KNOWNHOST_TYPE_PLAIN | LIBSSH2_KNOWNHOST_KEYENC_RAW | known_type->known_host_type,
                     &added) == 0) &&
                (added != nullptr) &&
                (::libssh2_knownhost_writeline(state.known, added, line.data(), line.size(), &line_length,
                                               LIBSSH2_KNOWNHOST_FILE_OPENSSH) == 0) &&
                (line_length > 0U) && (line_length < line.size())) {
                std::error_code ignored{};
                static_cast<void>(std::filesystem::create_directories(
                    std::filesystem::u8path(state.known_path).parent_path(), ignored));
                append_known_host_line(state.known_path, std::string_view{line.data(), line_length});
            }
        }
    }
    if (takt::is_ok(status)) {
        const unsigned int user_length{static_cast<unsigned int>(settings.user.size())};
        const char* const methods{::libssh2_userauth_list(state.session, settings.user.c_str(), user_length)};
        const std::string_view offered{(methods != nullptr) ? std::string_view{methods} : std::string_view{}};
        int result{LIBSSH2_ERROR_AUTHENTICATION_FAILED};
        if (::libssh2_userauth_authenticated(state.session) != 0) {
            result = 0;  // The server accepted "none".
        } else if (settings.password.empty()) {
            // No password: the keys of a running ssh-agent (Pageant or OpenSSH's agent on Windows).
            LIBSSH2_AGENT* const agent{::libssh2_agent_init(state.session)};
            if ((agent != nullptr) && (::libssh2_agent_connect(agent) == 0) &&
                (::libssh2_agent_list_identities(agent) == 0)) {
                libssh2_agent_publickey* identity{nullptr};
                libssh2_agent_publickey* previous{nullptr};
                // Bounded: the agent's list is finite; at most 32 keys are tried.
                for (std::uint32_t tries{0U};
                     (tries < 32U) && (result != 0) && (::libssh2_agent_get_identity(agent, &identity, previous) == 0);
                     ++tries) {
                    result = ::libssh2_agent_userauth(agent, settings.user.c_str(), identity);
                    previous = identity;
                }
                static_cast<void>(::libssh2_agent_disconnect(agent));
            }
            if (agent != nullptr) {
                ::libssh2_agent_free(agent);
            }
        } else if (offered.find("password") != std::string_view::npos) {
            result = ::libssh2_userauth_password_ex(state.session, settings.user.c_str(), user_length,
                                                    settings.password.c_str(),
                                                    static_cast<unsigned int>(settings.password.size()), nullptr);
        } else if (offered.find("keyboard-interactive") != std::string_view::npos) {
            state.password = settings.password;
            result = ::libssh2_userauth_keyboard_interactive_ex(state.session, settings.user.c_str(), user_length,
                                                                &answer_prompts);
            wipe(state.password);  // In place, its whole capacity: a move would leave a short one's bytes behind.
        } else {
            // The server offers neither: refused.
        }
        status = (result == 0) ? takt::Status::kOk : takt::Status::kPermissionDenied;
        if ((result != 0) && (result != LIBSSH2_ERROR_AUTHENTICATION_FAILED) &&
            (result != LIBSSH2_ERROR_PUBLICKEY_UNVERIFIED)) {
            status = status_of(result);
        }
    }
    if (!takt::is_ok(status)) {
        close();
    }
    return status;
}

takt::Status SshSession::run(const SshSettings& settings, const bool remember_host) noexcept {
    if ((state_ == nullptr) || (state_->session == nullptr)) {
        return takt::Status::kNotRunning;
    }
    takt::Status status{check_settings(settings)};
    if (takt::is_ok(status)) {
        status = log_in(settings, remember_host);  // Closes the session on error.
    } else {
        close();
    }
    State& state{*state_};
    if (takt::is_ok(status)) {
        state.channel = ::libssh2_channel_open_session(state.session);
        if (state.channel == nullptr) {
            status = status_of(::libssh2_session_last_errno(state.session));
        }
    }
    if (takt::is_ok(status) && settings.stdio_tunnel) {
        // The command's input and output are a byte stream (the tunnel's): no terminal, which would change its bytes,
        // and its standard error kept apart, as the text read() gives.
        state.stdio = true;
        state.has_terminal = false;
        ::libssh2_channel_handle_extended_data2(state.channel, LIBSSH2_CHANNEL_EXTENDED_DATA_NORMAL);
        const int executed{::libssh2_channel_exec(state.channel, settings.command.c_str())};
        status = (executed == 0) ? takt::Status::kOk : status_of(executed);
    } else if (takt::is_ok(status)) {
        // A pseudo-terminal, as `ssh -t`: lines come as they are written, and hanging it up ends the command (stop).
        // "dumb": programs do not draw; 1000 columns: they do not cut their lines. Refused: no terminal.
        constexpr std::string_view kTerminal{"dumb"};
        state.has_terminal = (::libssh2_channel_request_pty_ex(state.channel, kTerminal.data(),
                                                               static_cast<unsigned int>(kTerminal.size()), nullptr, 0U,
                                                               1000, 50, 0, 0) == 0);
        ::libssh2_channel_handle_extended_data2(state.channel, LIBSSH2_CHANNEL_EXTENDED_DATA_MERGE);
        const int executed{::libssh2_channel_exec(state.channel, settings.command.c_str())};
        status = (executed == 0) ? takt::Status::kOk : status_of(executed);
    }
    if (takt::is_ok(status)) {
        // From here the output is read without blocking, so that stop() is noticed within read()'s timeout.
        ::libssh2_session_set_blocking(state.session, 0);
        state.ended = false;
        state.channel_closed = false;
        state.exit_status = -1;
        state.exit_signal.clear();
        state.stop_step = 0U;
        state.stop_result = StopResult::kNotStopped;
    } else {
        close();
    }
    return status;
}

namespace {

/// Writes all of @p bytes to @p channel, blocking (with the session's timeout).
takt::Status write_channel(LIBSSH2_CHANNEL* const channel, const takt::Span<const std::uint8_t> bytes) noexcept {
    takt::Status status{takt::Status::kOk};
    std::size_t written{0U};
    // Bounded by the bytes: each round writes at least one, or ends with an error.
    while (takt::is_ok(status) && (written < bytes.size())) {
        const takt::Span<const std::uint8_t> rest{bytes.subspan(written)};
        // Deviation (MISRA C++:2023 Rule 8.2.5): libssh2 takes the bytes as char.
        const ssize_t sent{::libssh2_channel_write(channel, reinterpret_cast<const char*>(rest.data()), rest.size())};
        if (sent > 0) {
            written += static_cast<std::size_t>(sent);
        } else {
            status = (sent == 0) ? takt::Status::kDisconnected : status_of(static_cast<int>(sent));
        }
    }
    return status;
}

/// Reads the server's answer to the end of a file (SCP): one byte, 0 when the file is written; 1 or 2 then a line, the
/// server's message (into @p error). Blocking, with the session's timeout.
takt::Status read_answer(LIBSSH2_CHANNEL* const channel, std::string& error) noexcept {
    std::array<char, 1U> answer{};
    const ssize_t got{::libssh2_channel_read(channel, answer.data(), answer.size())};
    if (got <= 0) {
        return (got == 0) ? takt::Status::kDisconnected : status_of(static_cast<int>(got));
    }
    if (answer[0U] == '\0') {
        return takt::Status::kOk;
    }
    // Bounded: at most kMaxAnswerBytes bytes of the message, up to its end of line.
    constexpr std::size_t kMaxAnswerBytes{1024U};
    bool line_ended{false};
    for (std::size_t i{0U}; (i < kMaxAnswerBytes) && !line_ended; ++i) {
        std::array<char, 1U> character{};
        line_ended =
            (::libssh2_channel_read(channel, character.data(), character.size()) != 1) || (character[0U] == '\n');
        if (!line_ended) {
            error.push_back(character[0U]);
        }
    }
    return takt::Status::kSystemError;
}

/// The SCP copy's channel for @p size bytes to @p remote_path; @p error set to the server's words when it refuses.
LIBSSH2_CHANNEL* open_copy(LIBSSH2_SESSION* const session, const std::string& remote_path, const std::uint64_t size,
                           takt::Status& status, std::string& error) noexcept {
    constexpr int kMode{0x1A4};  // Octal 0644: rw-r--r--, as scp gives a new file.
    LIBSSH2_CHANNEL* const channel{
        ::libssh2_scp_send64(session, remote_path.c_str(), kMode, static_cast<libssh2_int64_t>(size), 0, 0)};
    if (channel == nullptr) {
        char* message{nullptr};
        int length{0};
        const int code{::libssh2_session_last_error(session, &message, &length, 0)};
        status = status_of(code);
        if ((message != nullptr) && (length > 0)) {
            error.assign(message, static_cast<std::size_t>(length));
        }
    }
    return channel;
}

}  // namespace

takt::Status SshSession::send_file(const SshSettings& settings, const bool remember_host, const std::string& local_path,
                                   const std::string& remote_path, FileTransfer& progress,
                                   std::string& error) noexcept {
    error.clear();
    progress.copied.store(0U);
    progress.total.store(0U);
    if ((state_ == nullptr) || (state_->session == nullptr)) {
        return takt::Status::kNotRunning;
    }
    State& state{*state_};
    takt::File file{};
    takt::Status status{valid_remote_path(remote_path) ? file.open(local_path.c_str(), takt::FileOptions{})
                                                       : takt::Status::kInvalidArgument};
    std::uint64_t size{0U};
    if (takt::is_ok(status)) {
        const takt::Result<std::uint64_t> length{file.size()};
        status = length.status();
        size = length.has_value() ? length.value() : 0U;
    }
    if (takt::is_ok(status)) {
        status = log_in(settings, remember_host);
    }
    if (takt::is_ok(status)) {
        progress.total.store(size);
        state.channel = open_copy(state.session, remote_path, size, status, error);
    }
    std::array<std::uint8_t, kScpChunkBytes> buffer{};
    std::uint64_t sent{0U};
    // Bounded by the file's size: each round sends at least one byte, or ends.
    while (takt::is_ok(status) && (sent < size)) {
        const std::size_t want{static_cast<std::size_t>(std::min<std::uint64_t>(size - sent, kScpChunkBytes))};
        const takt::Result<std::size_t> got{file.read(takt::Span<std::uint8_t>{buffer.data(), want})};
        if (stop_.load()) {
            status = takt::Status::kInterrupted;
        } else if (!got.has_value()) {
            status = got.status();
        } else if (got.value() == 0U) {
            status = takt::Status::kOutOfRange;  // The file got shorter since its size was read.
        } else {
            status = write_channel(state.channel, takt::Span<const std::uint8_t>{buffer.data(), got.value()});
            sent += got.value();
            progress.copied.store(sent);
        }
    }
    if (takt::is_ok(status)) {
        // The SCP protocol's end of a file: a zero byte, which the server's scp answers once it has written the file
        // (without it, OpenSSH's scp writes the file but ends with exit status 1).
        constexpr std::array<std::uint8_t, 1U> kEndOfFile{{0U}};
        status = write_channel(state.channel, takt::Span<const std::uint8_t>{kEndOfFile.data(), kEndOfFile.size()});
        if (takt::is_ok(status)) {
            status = read_answer(state.channel, error);
        }
    }
    if (takt::is_ok(status)) {
        // No more files: the server's scp ends, and says how with its exit status.
        static_cast<void>(::libssh2_channel_send_eof(state.channel));
        static_cast<void>(::libssh2_channel_wait_eof(state.channel));
        if (::libssh2_channel_close(state.channel) == 0) {
            static_cast<void>(::libssh2_channel_wait_closed(state.channel));
            state.channel_closed = true;
            const int exit_status{::libssh2_channel_get_exit_status(state.channel)};
            if (exit_status != 0) {
                status = takt::Status::kSystemError;
                error = "scp on the server ended with exit status " + std::to_string(exit_status);
            }
        }
    }
    static_cast<void>(file.close());
    close();
    return status;
}

namespace {

/// Reads exactly out.size() bytes from @p channel, blocking (with the session's timeout); stops early (kInterrupted)
/// when @p stop is set.
takt::Status read_channel(LIBSSH2_CHANNEL* const channel, const takt::Span<std::uint8_t> out,
                          const std::atomic<bool>& stop) noexcept {
    takt::Status status{takt::Status::kOk};
    std::size_t got{0U};
    // Bounded by the bytes: each round reads at least one, or ends with an error.
    while (takt::is_ok(status) && (got < out.size())) {
        const takt::Span<std::uint8_t> rest{out.subspan(got)};
        // Deviation (MISRA C++:2023 Rule 8.2.5): libssh2 takes the bytes as char.
        const ssize_t count{::libssh2_channel_read(channel, reinterpret_cast<char*>(rest.data()), rest.size())};
        if (stop.load()) {
            status = takt::Status::kInterrupted;
        } else if (count > 0) {
            got += static_cast<std::size_t>(count);
        } else {
            status = (count == 0) ? takt::Status::kDisconnected : status_of(static_cast<int>(count));
        }
    }
    return status;
}

}  // namespace

takt::Status SshSession::receive_file(const SshSettings& settings, const bool remember_host,
                                      const std::string& remote_path, const std::string& local_path,
                                      const std::uint64_t max_bytes, FileTransfer& progress,
                                      std::string& error) noexcept {
    error.clear();
    progress.copied.store(0U);
    progress.total.store(0U);
    if ((state_ == nullptr) || (state_->session == nullptr)) {
        return takt::Status::kNotRunning;
    }
    State& state{*state_};
    takt::Status status{(valid_remote_path(remote_path) && !local_path.empty()) ? log_in(settings, remember_host)
                                                                                : takt::Status::kInvalidArgument};
    std::uint64_t size{0U};
    if (takt::is_ok(status)) {
        libssh2_struct_stat information{};
        state.channel = ::libssh2_scp_recv2(state.session, remote_path.c_str(), &information);
        if (state.channel == nullptr) {
            char* message{nullptr};
            int length{0};
            status = status_of(::libssh2_session_last_error(state.session, &message, &length, 0));
            if ((message != nullptr) && (length > 0)) {
                error.assign(message, static_cast<std::size_t>(length));
            }
        } else {
            size = static_cast<std::uint64_t>(information.st_size);
            progress.total.store(size);
            if ((max_bytes > 0U) && (size > max_bytes)) {
                status = takt::Status::kResourceLimit;  // Refused before any of it comes: close() ends the copy.
            }
        }
    }
    // Into "<local>.part" first, so that a failed copy never replaces the file there.
    const std::string part{local_path + ".part"};
    takt::File file{};
    bool created{false};
    if (takt::is_ok(status)) {
        takt::FileOptions options{};
        options.access = takt::FileAccess::kWriteOnly;
        options.creation = takt::FileCreation::kCreateOrTruncate;
        status = file.open(part.c_str(), options);
        created = takt::is_ok(status);
    }
    std::array<std::uint8_t, kScpChunkBytes> buffer{};
    std::uint64_t received{0U};
    // Bounded by the file's size: each round receives at least one byte, or ends.
    while (takt::is_ok(status) && (received < size)) {
        const std::size_t want{static_cast<std::size_t>(std::min<std::uint64_t>(size - received, kScpChunkBytes))};
        const takt::Span<std::uint8_t> chunk{buffer.data(), want};
        status = read_channel(state.channel, chunk, stop_);
        if (takt::is_ok(status)) {
            status = file.write_all(takt::Span<const std::uint8_t>{chunk.data(), chunk.size()});
        }
        if (takt::is_ok(status)) {
            received += want;
            progress.copied.store(received);
        }
    }
    if (takt::is_ok(status)) {
        // The SCP protocol's end of a file: the server's zero byte (or 1 or 2 and its message), then ours.
        status = read_answer(state.channel, error);
    }
    if (takt::is_ok(status)) {
        constexpr std::array<std::uint8_t, 1U> kAnswer{{0U}};
        status = write_channel(state.channel, takt::Span<const std::uint8_t>{kAnswer.data(), kAnswer.size()});
        static_cast<void>(::libssh2_channel_send_eof(state.channel));
    }
    const takt::Status closed{created ? file.close() : takt::Status::kOk};
    if (takt::is_ok(status)) {
        status = closed;
    }
    if (takt::is_ok(status)) {
        status = takt::rename_file(part.c_str(), local_path.c_str());
    }
    if (!takt::is_ok(status) && created) {
        static_cast<void>(takt::remove_file(part.c_str()));
    }
    close();
    return status;
}

takt::Status SshSession::open_sftp(const SshSettings& settings, const bool remember_host) noexcept {
    if ((state_ == nullptr) || (state_->session == nullptr)) {
        return takt::Status::kNotRunning;
    }
    takt::Status status{log_in(settings, remember_host)};  // Closes the session on error.
    State& state{*state_};
    if (takt::is_ok(status)) {
        state.sftp = ::libssh2_sftp_init(state.session);
        if (state.sftp == nullptr) {
            // A server without SFTP refuses the subsystem (or ends its channel at once): a channel failure.
            const int error{::libssh2_session_last_errno(state.session)};
            status = (error == LIBSSH2_ERROR_CHANNEL_FAILURE) ? takt::Status::kNotSupported : status_of(error);
        }
    }
    if (!takt::is_ok(status)) {
        close();
    }
    return status;
}

namespace {

/// An SFTP request's error @p code (libssh2's, or the server's own status for LIBSSH2_ERROR_SFTP_PROTOCOL) as a
/// Status.
takt::Status sftp_status(LIBSSH2_SFTP* const sftp, const int code) noexcept {
    if (code != LIBSSH2_ERROR_SFTP_PROTOCOL) {
        return status_of(code);
    }
    const unsigned long reply{::libssh2_sftp_last_error(sftp)};
    takt::Status status{takt::Status::kSystemError};
    if ((reply == LIBSSH2_FX_NO_SUCH_FILE) || (reply == LIBSSH2_FX_NO_SUCH_PATH)) {
        status = takt::Status::kNotFound;
    } else if (reply == LIBSSH2_FX_PERMISSION_DENIED) {
        status = takt::Status::kPermissionDenied;
    } else if (reply == LIBSSH2_FX_NOT_A_DIRECTORY) {
        status = takt::Status::kInvalidArgument;
    } else {
        // Another refusal (LIBSSH2_FX_FAILURE, ...).
    }
    return status;
}

// libssh2's SFTP flags and modes, unsigned as the attributes' fields.
constexpr unsigned long kHasSize{static_cast<unsigned long>(LIBSSH2_SFTP_ATTR_SIZE)};
constexpr unsigned long kHasMode{static_cast<unsigned long>(LIBSSH2_SFTP_ATTR_PERMISSIONS)};
constexpr unsigned long kHasTimes{static_cast<unsigned long>(LIBSSH2_SFTP_ATTR_ACMODTIME)};
constexpr unsigned long kTypeMask{static_cast<unsigned long>(LIBSSH2_SFTP_S_IFMT)};
constexpr unsigned long kFolderType{static_cast<unsigned long>(LIBSSH2_SFTP_S_IFDIR)};
constexpr unsigned long kLinkType{static_cast<unsigned long>(LIBSSH2_SFTP_S_IFLNK)};

bool is_folder_mode(const unsigned long permissions) noexcept {
    return (permissions & kTypeMask) == kFolderType;
}

bool is_link_mode(const unsigned long permissions) noexcept {
    return (permissions & kTypeMask) == kLinkType;
}

/// Whether @p path on the server is a folder, and its size (a link followed): kOk with @p folder and @p size (left
/// as it was when the server does not say), or the request's error.
takt::Status stat_path(LIBSSH2_SFTP* const sftp, const std::string& path, bool& folder, std::uint64_t& size) noexcept {
    LIBSSH2_SFTP_ATTRIBUTES attributes{};
    const int code{::libssh2_sftp_stat_ex(sftp, path.c_str(), static_cast<unsigned int>(path.size()), LIBSSH2_SFTP_STAT,
                                          &attributes)};
    if (code != 0) {
        return sftp_status(sftp, code);
    }
    folder = ((attributes.flags & kHasMode) != 0U) && is_folder_mode(attributes.permissions);
    if ((attributes.flags & kHasSize) != 0U) {
        size = attributes.filesize;
    }
    return takt::Status::kOk;
}

/// Follows the link @p entry of the folder @p folder: whether it leads to a folder, and the size of what it leads to.
/// @return kOk (also for a broken link, or one the user may not follow: it stays a file); kTimeout; kDisconnected.
takt::Status follow_link(LIBSSH2_SFTP* const sftp, const std::string& folder, RemoteEntry& entry) noexcept {
    bool target_folder{false};
    std::uint64_t size{entry.size};
    const takt::Status status{stat_path(sftp, join_remote_path(folder, entry.name), target_folder, size)};
    if ((status == takt::Status::kTimeout) || (status == takt::Status::kDisconnected)) {
        return status;
    }
    entry.folder = target_folder;
    if (takt::is_ok(status)) {
        entry.size = size;
    }
    return takt::Status::kOk;
}

/// Reads the entries of the open folder @p handle into @p folder (at most kMaxRemoteEntries), following at most
/// kMaxFollowedLinks links.
takt::Status read_folder(LIBSSH2_SFTP* const sftp, LIBSSH2_SFTP_HANDLE* const handle, RemoteFolder& folder) noexcept {
    takt::Status status{takt::Status::kOk};
    std::array<char, 1024U> name{};
    std::size_t followed{0U};
    bool ended{false};
    // Bounded: kMaxRemoteEntries entries, "." and "..", and one more to know whether there are more.
    for (std::size_t round{0U}; takt::is_ok(status) && !ended && (round < (kMaxRemoteEntries + 3U)); ++round) {
        LIBSSH2_SFTP_ATTRIBUTES attributes{};
        const int length{::libssh2_sftp_readdir_ex(handle, name.data(), name.size(), nullptr, 0U, &attributes)};
        if (length < 0) {
            status = sftp_status(sftp, length);
            continue;
        }
        if (length == 0) {
            ended = true;
            continue;
        }
        const std::string_view text{name.data(), static_cast<std::size_t>(length)};
        if ((text == ".") || (text == "..")) {
            continue;
        }
        if (folder.entries.size() >= kMaxRemoteEntries) {
            folder.more = true;
            ended = true;
            continue;
        }
        RemoteEntry entry{};
        entry.name = std::string{text};
        const bool has_mode{(attributes.flags & kHasMode) != 0U};
        entry.folder = has_mode && is_folder_mode(attributes.permissions);
        entry.link = has_mode && is_link_mode(attributes.permissions);
        if ((attributes.flags & kHasSize) != 0U) {
            entry.size = attributes.filesize;
        }
        if ((attributes.flags & kHasTimes) != 0U) {
            entry.modified = static_cast<std::int64_t>(attributes.mtime);
        }
        if (entry.link && (followed < kMaxFollowedLinks)) {
            ++followed;
            status = follow_link(sftp, folder.path, entry);
        }
        folder.entries.push_back(std::move(entry));
    }
    return status;
}

}  // namespace

takt::Status SshSession::list_folder(const std::string& path, RemoteFolder& folder) noexcept {
    folder = RemoteFolder{};
    if ((state_ == nullptr) || (state_->sftp == nullptr)) {
        return takt::Status::kNotRunning;
    }
    if ((path.size() > kMaxRemotePathBytes) ||
        (path.find_first_of(std::string_view{"\r\n\0", 3U}) != std::string::npos)) {
        return takt::Status::kInvalidArgument;
    }
    LIBSSH2_SFTP* const sftp{state_->sftp};
    // The full path first: "" and "." are the home folder, and a relative path is from it.
    const std::string asked{path.empty() ? std::string{"."} : path};
    std::array<char, kMaxRemotePathBytes + 1U> resolved{};
    const int length{::libssh2_sftp_symlink_ex(sftp, asked.c_str(), static_cast<unsigned int>(asked.size()),
                                               resolved.data(), static_cast<unsigned int>(resolved.size()),
                                               LIBSSH2_SFTP_REALPATH)};
    takt::Status status{(length > 0) ? takt::Status::kOk : sftp_status(sftp, length)};
    if (takt::is_ok(status)) {
        folder.path.assign(resolved.data(), static_cast<std::size_t>(length));
        bool is_folder{false};
        std::uint64_t size{0U};
        status = stat_path(sftp, folder.path, is_folder, size);
        if (takt::is_ok(status) && !is_folder) {
            status = takt::Status::kInvalidArgument;
        }
    }
    if (takt::is_ok(status)) {
        LIBSSH2_SFTP_HANDLE* const handle{::libssh2_sftp_open_ex(
            sftp, folder.path.c_str(), static_cast<unsigned int>(folder.path.size()), 0UL, 0L, LIBSSH2_SFTP_OPENDIR)};
        if (handle == nullptr) {
            status = sftp_status(sftp, ::libssh2_session_last_errno(state_->session));
        } else {
            status = read_folder(sftp, handle, folder);
            static_cast<void>(::libssh2_sftp_close_handle(handle));
        }
    }
    if (takt::is_ok(status)) {
        sort_remote_entries(folder.entries);
    } else {
        const std::string kept{folder.path};
        folder = RemoteFolder{};
        folder.path = kept;
        if ((status == takt::Status::kTimeout) || (status == takt::Status::kDisconnected)) {
            close();  // The connection is of no more use.
        }
    }
    return status;
}

namespace {

/// What read() waits for: the session's socket (to read; to write when libssh2 waits to), and the tunnel's sockets.
struct WaitFor final {
    libssh2_socket_t session{kNoSocket};
    int directions{0};                     // libssh2_session_block_directions()
    libssh2_socket_t listener{kNoSocket};  // a connection to take
    libssh2_socket_t client{kNoSocket};
    bool client_read{false};   // room for its bytes
    bool client_write{false};  // bytes wait for it
};

/// Waits at most @p timeout until any of @p what's sockets is ready (or reports an error or a hang-up).
void wait_for_any(const WaitFor& what, const std::chrono::milliseconds timeout) noexcept {
    const std::int64_t ms{(timeout.count() < 0) ? 0 : ((timeout.count() > 60000) ? 60000 : timeout.count())};
#if defined(_WIN32)
    using Entry = WSAPOLLFD;
    constexpr SHORT kIn{POLLRDNORM};
    constexpr SHORT kOut{POLLWRNORM};
#else
    using Entry = pollfd;
    constexpr short kIn{POLLIN};
    constexpr short kOut{POLLOUT};
#endif
    std::array<Entry, 3U> entries{};
    std::size_t count{0U};
    entries[count].fd = what.session;
    // Always to read: the server may send on any channel. To write only when libssh2 has bytes waiting to go.
    entries[count].events = static_cast<decltype(entries[0U].events)>(
        kIn | (((what.directions & LIBSSH2_SESSION_BLOCK_OUTBOUND) != 0) ? kOut : 0));
    ++count;
    if (what.listener != kNoSocket) {
        entries[count].fd = what.listener;
        entries[count].events = kIn;
        ++count;
    }
    if ((what.client != kNoSocket) && (what.client_read || what.client_write)) {
        entries[count].fd = what.client;
        entries[count].events =
            static_cast<decltype(entries[0U].events)>((what.client_read ? kIn : 0) | (what.client_write ? kOut : 0));
        ++count;
    }
#if defined(_WIN32)
    static_cast<void>(::WSAPoll(entries.data(), static_cast<ULONG>(count), static_cast<INT>(ms)));
#else
    static_cast<void>(::poll(entries.data(), count, static_cast<int>(ms)));
#endif
}

/// Sends the command the signal @p name, blocking for at most a second (libssh2 is non-blocking while reading).
void send_signal(LIBSSH2_SESSION* const session, LIBSSH2_CHANNEL* const channel, const char* const name) noexcept {
    ::libssh2_session_set_blocking(session, 1);
    ::libssh2_session_set_timeout(session, 1000L);
    static_cast<void>(::libssh2_channel_signal_ex(channel, name, std::strlen(name)));
    ::libssh2_session_set_blocking(session, 0);
}

}  // namespace

takt::Status SshSession::read(const takt::Span<char> out, std::size_t& count, bool& ended,
                              const std::chrono::milliseconds timeout) noexcept {
    count = 0U;
    ended = false;
    if ((state_ == nullptr) || (state_->channel == nullptr)) {
        return takt::Status::kNotRunning;
    }
    State& state{*state_};
    if (state.ended) {
        ended = true;
        return takt::Status::kOk;
    }
    if (stop_.load()) {
        // End the command on the server first; its output is still read until it ends.
        const auto now{std::chrono::steady_clock::now()};
        if (state.stop_step == 0U) {
            send_signal(state.session, state.channel, "TERM");
            ::libssh2_session_set_blocking(state.session, 1);
            static_cast<void>(::libssh2_channel_send_eof(state.channel));  // Commands that read their input end too.
            ::libssh2_session_set_blocking(state.session, 0);
            state.stop_step = 1U;
            state.step_time = now;
        } else if ((state.stop_step == 1U) && ((now - state.step_time) >= kStopGrace)) {
            send_signal(state.session, state.channel, "KILL");
            state.stop_step = 2U;
            state.step_time = now;
        } else if ((state.stop_step == 2U) && ((now - state.step_time) >= kStopGrace)) {
            // The signals did not end it (a server that refuses them): closing the channel makes the server hang
            // up the command's terminal, which ends it and what it started.
            ::libssh2_session_set_blocking(state.session, 1);
            ::libssh2_session_set_timeout(state.session, 2000L);
            static_cast<void>(::libssh2_channel_close(state.channel));
            ::libssh2_session_set_blocking(state.session, 0);
            state.channel_closed = true;
            state.ended = true;
            state.stop_result = state.has_terminal ? StopResult::kHungUp : StopResult::kGaveUp;
            ended = true;
            return takt::Status::kOk;
        } else {
            // Waiting for the command to end.
        }
    }
    if (state.stdio && (state.buffers == nullptr)) {
        drop_standard_output();  // No connection takes it (none yet, or it ended): it must not fill the window.
    }
    const bool tunnel_moved{move_tunnel()};
    // With stdio_tunnel the text is the command's standard error; its output is the tunnel's (move_tunnel()).
    const int stream{state.stdio ? SSH_EXTENDED_DATA_STDERR : 0};
    ssize_t got{::libssh2_channel_read_ex(state.channel, stream, out.data(), out.size())};
    if (got == LIBSSH2_ERROR_EAGAIN) {
        // That read may have taken the tunnel's packets in from the socket, where a wait would not see them: they are
        // moved first, and the wait only comes when nothing moved.
        const bool moved_again{move_tunnel()};
        if (!tunnel_moved && !moved_again) {
            WaitFor what{};
            what.session = state.socket;
            what.directions = ::libssh2_session_block_directions(state.session);
            what.listener = state.listener;
            what.client = state.client;
            if ((state.client != kNoSocket) && (state.buffers != nullptr) && (state.tunnel != nullptr)) {
                // Only once the channel is open: before that gdb's bytes wait, and waking for them would spin.
                what.client_read = state.buffers->to_server.empty() && !state.client_ended;
                what.client_write = !state.buffers->to_client.empty();
            }
            wait_for_any(what, timeout);
        }
        static_cast<void>(move_tunnel());
        if (state.stdio && (state.buffers == nullptr)) {
            drop_standard_output();
        }
        got = ::libssh2_channel_read_ex(state.channel, stream, out.data(), out.size());
    }
    takt::Status status{takt::Status::kOk};
    if (got > 0) {
        count = static_cast<std::size_t>(got);
    } else if ((got == 0) || (got == LIBSSH2_ERROR_EAGAIN)) {
        if (::libssh2_channel_eof(state.channel) != 0) {
            // The output has ended: close the channel and wait for the server's close, after which the exit status
            // or signal is known (it may come after the end of the output).
            ::libssh2_session_set_blocking(state.session, 1);
            ::libssh2_session_set_timeout(state.session, 2000L);
            if (::libssh2_channel_close(state.channel) == 0) {
                static_cast<void>(::libssh2_channel_wait_closed(state.channel));
            }
            state.channel_closed = true;
            state.exit_status = ::libssh2_channel_get_exit_status(state.channel);
            char* signal_name{nullptr};
            std::size_t signal_length{0U};
            if ((::libssh2_channel_get_exit_signal(state.channel, &signal_name, &signal_length, nullptr, nullptr,
                                                   nullptr, nullptr) == 0) &&
                (signal_name != nullptr)) {
                state.exit_signal.assign(signal_name, signal_length);
                // NOLINTNEXTLINE(cppcoreguidelines-no-malloc, hicpp-no-malloc): libssh2 allocates it with malloc().
                std::free(signal_name);
            }
            ::libssh2_session_set_blocking(state.session, 0);
            state.ended = true;
            state.stop_result = stop_.load() ? StopResult::kEnded : StopResult::kNotStopped;
            ended = true;
        }
    } else {
        status = status_of(static_cast<int>(got));
        if (status == takt::Status::kSystemError) {
            status = takt::Status::kDisconnected;
        }
    }
    return status;
}

takt::Status SshSession::open_tunnel(const std::string& remote_host, const std::uint16_t remote_port,
                                     std::uint16_t& local_port) noexcept {
    local_port = 0U;
    if ((state_ == nullptr) || (state_->channel == nullptr) || state_->ended) {
        return takt::Status::kNotRunning;
    }
    State& state{*state_};
    if (state.tunnel_used) {
        return takt::Status::kAlreadyRunning;
    }
    if (remote_host.empty() || (remote_host.size() > kMaxHostBytes) || (remote_host.find('\0') != std::string::npos) ||
        (remote_port == 0U) || state.stdio) {
        return takt::Status::kInvalidArgument;
    }
    return listen_for_tunnel(remote_host, remote_port, local_port);
}

takt::Status SshSession::open_stdio_tunnel(std::uint16_t& local_port) noexcept {
    local_port = 0U;
    if ((state_ == nullptr) || (state_->channel == nullptr) || state_->ended) {
        return takt::Status::kNotRunning;
    }
    State& state{*state_};
    if (state.tunnel_used) {
        return takt::Status::kAlreadyRunning;
    }
    if (!state.stdio) {
        return takt::Status::kInvalidArgument;
    }
    return listen_for_tunnel(std::string{}, 0U, local_port);
}

void SshSession::drop_standard_output() noexcept {
    if ((state_ == nullptr) || (state_->channel == nullptr) || state_->channel_closed) {
        return;
    }
    std::array<char, 16384U> ignored{};
    // Bounded: at most 16 reads of what is waiting; the rest is dropped by the next read().
    for (std::uint32_t round{0U}; round < 16U; ++round) {
        if (::libssh2_channel_read(state_->channel, ignored.data(), ignored.size()) <= 0) {
            break;
        }
    }
}

void SshSession::set_tunnel_peer_check(const TunnelPeerCheck check, void* const context) noexcept {
    peer_check_ = check;
    peer_context_ = context;
}

takt::Status SshSession::listen_for_tunnel(const std::string& remote_host, const std::uint16_t remote_port,
                                           std::uint16_t& local_port) noexcept {
    State& state{*state_};
    state.buffers = std::unique_ptr<State::Buffers>{new (std::nothrow) State::Buffers{}};
    if (state.buffers == nullptr) {
        return takt::Status::kSystemError;
    }
    const takt::Status listening{listen_on_loopback(state.listener, state.tunnel_local_port)};
    if (!takt::is_ok(listening)) {
        state.buffers.reset();
        return listening;
    }
    state.tunnel_used = true;
    state.tunnel_host = remote_host;
    state.tunnel_port = remote_port;
    state.client_ended = false;
    state.server_ended = false;
    tunnel_state_.store(static_cast<std::uint8_t>(TunnelState::kListening));
    local_port = state.tunnel_local_port;
    return takt::Status::kOk;
}

bool SshSession::move_tunnel() noexcept {
    if ((state_ == nullptr) || (state_->session == nullptr) || (state_->buffers == nullptr)) {
        return false;
    }
    State& state{*state_};
    bool moved{false};
    if ((state.listener != kNoSocket) && (state.client == kNoSocket)) {
        // gdb's connection: the first one that the peer check accepts (any first one without a check).
        sockaddr_in peer{};
        socklen_t peer_length{static_cast<socklen_t>(sizeof(peer))};
        // Deviation (MISRA C++:2023 Rule 8.2.5): accept() takes the IPv4 address as the generic sockaddr.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        libssh2_socket_t accepted{::accept(state.listener, reinterpret_cast<sockaddr*>(&peer), &peer_length)};
        if (accepted != kNoSocket) {
            const bool loopback{(peer.sin_family == AF_INET) && (ntohl(peer.sin_addr.s_addr) == INADDR_LOOPBACK)};
            const bool accepted_peer{loopback &&
                                     ((peer_check_ == nullptr) ||
                                      peer_check_(ntohs(peer.sin_port), state.tunnel_local_port, peer_context_))};
            if (accepted_peer) {
                no_inherit(accepted);
                set_non_blocking(accepted, true);
                set_no_delay(accepted);
                state.client = accepted;
                close_socket(state.listener);
                tunnel_state_.store(
                    static_cast<std::uint8_t>(state.stdio ? TunnelState::kOpen : TunnelState::kConnecting));
            } else {
                // Another program on this machine: never given the tunnel. The listener waits for gdb's.
                close_socket(accepted);
                refused_connections_.fetch_add(1U);
            }
            moved = true;
        }
    }
    if (state.stdio) {
        // The far end is the command's own input and output: nothing to open.
    } else if ((state.client != kNoSocket) && (state.tunnel == nullptr)) {
        // Non-blocking: called again (the same arguments) until the server answers.
        constexpr std::string_view kOrigin{"127.0.0.1"};
        state.tunnel = ::libssh2_channel_direct_tcpip_ex(state.session, state.tunnel_host.c_str(),
                                                         static_cast<int>(state.tunnel_port), kOrigin.data(),
                                                         static_cast<int>(state.tunnel_local_port));
        if (state.tunnel != nullptr) {
            tunnel_state_.store(static_cast<std::uint8_t>(TunnelState::kOpen));
            moved = true;
        } else if (::libssh2_session_last_errno(state.session) != LIBSSH2_ERROR_EAGAIN) {
            close_tunnel(TunnelState::kRefused);  // gdb then sees its connection closed.
            return true;
        } else {
            // The server has not answered yet.
        }
    }
    // The channel the bytes go through: the command's own (stdio_tunnel) once gdb is connected, else the forwarded one.
    LIBSSH2_CHANNEL* const far_end{
        state.stdio ? (((state.client != kNoSocket) && !state.channel_closed) ? state.channel : nullptr)
                    : state.tunnel};
    if (far_end == nullptr) {
        return moved;
    }
    State::Buffer& up{state.buffers->to_server};
    State::Buffer& down{state.buffers->to_client};
    // Bounded: at most 16 rounds, each moving at most one buffer each way; it stops as soon as a round moves nothing.
    bool step{true};
    for (std::uint32_t round{0U}; step && (round < 16U); ++round) {
        step = false;
        if (up.empty() && !state.client_ended) {
            const std::int64_t got{receive_some(state.client, up.bytes.data(), up.bytes.size())};
            if (got > 0) {
                up.size = static_cast<std::size_t>(got);
                up.sent = 0U;
                step = true;
            } else if ((got == 0) || !would_block()) {
                state.client_ended = true;  // gdb closed it (or it failed).
                step = true;
            } else {
                // Nothing from gdb now.
            }
        }
        if (!up.empty()) {
            const ssize_t written{::libssh2_channel_write(far_end, up.bytes.data() + up.sent, up.size - up.sent)};
            if (written > 0) {
                up.sent += static_cast<std::size_t>(written);
                step = true;
            } else if (written != LIBSSH2_ERROR_EAGAIN) {
                close_tunnel(TunnelState::kClosed);
                return true;
            } else {
                // The channel's window or the socket is full: later.
            }
        }
        if (down.empty() && !state.server_ended) {
            const ssize_t got{::libssh2_channel_read(far_end, down.bytes.data(), down.bytes.size())};
            if (got > 0) {
                down.size = static_cast<std::size_t>(got);
                down.sent = 0U;
                step = true;
            } else if (((got == 0) || (got == LIBSSH2_ERROR_EAGAIN)) && (::libssh2_channel_eof(far_end) == 0)) {
                // Nothing from the server now.
            } else {
                state.server_ended = true;  // The end of file (or an error).
                step = true;
            }
        }
        if (!down.empty()) {
            const std::int64_t sent{send_some(state.client, down.bytes.data() + down.sent, down.size - down.sent)};
            if (sent > 0) {
                down.sent += static_cast<std::size_t>(sent);
                step = true;
            } else if (!would_block()) {
                state.client_ended = true;  // gdb is gone: what it was owed cannot reach it.
                down.sent = down.size;
                step = true;
            } else {
                // gdb has not read what it was sent yet.
            }
        }
        // gdb's side ended once its bytes are passed on; the server's once its bytes have reached gdb.
        if ((state.client_ended && up.empty()) || (state.server_ended && down.empty())) {
            close_tunnel(TunnelState::kClosed);
            return true;
        }
        moved = moved || step;
    }
    return moved;
}

void SshSession::close_tunnel(const TunnelState next) noexcept {
    if (state_ == nullptr) {
        return;
    }
    State& state{*state_};
    close_socket(state.listener);
    close_socket(state.client);
    if ((state.tunnel != nullptr) && (state.session != nullptr)) {
        // Closing sends a message: blocking for it (with a short timeout), then as it was.
        const int was_blocking{::libssh2_session_get_blocking(state.session)};
        ::libssh2_session_set_blocking(state.session, 1);
        ::libssh2_session_set_timeout(state.session, 1000L);
        static_cast<void>(::libssh2_channel_close(state.tunnel));
        static_cast<void>(::libssh2_channel_free(state.tunnel));
        ::libssh2_session_set_blocking(state.session, was_blocking);
    }
    if (state.stdio && (state.channel != nullptr) && !state.channel_closed && (state.session != nullptr) &&
        (next != TunnelState::kListening)) {
        // gdb's side has gone: the command's input ends, so gdbserver ends too (and the program it started).
        const int was_blocking{::libssh2_session_get_blocking(state.session)};
        ::libssh2_session_set_blocking(state.session, 1);
        ::libssh2_session_set_timeout(state.session, 1000L);
        static_cast<void>(::libssh2_channel_send_eof(state.channel));
        ::libssh2_session_set_blocking(state.session, was_blocking);
    }
    state.tunnel = nullptr;
    state.buffers.reset();
    tunnel_state_.store(static_cast<std::uint8_t>(next));
}

std::int32_t SshSession::exit_status() const noexcept {
    return ((state_ != nullptr) && state_->ended && state_->exit_signal.empty()) ? state_->exit_status : -1;
}

std::string SshSession::exit_signal() const noexcept {
    return ((state_ != nullptr) && state_->ended) ? state_->exit_signal : std::string{};
}

SshSession::StopResult SshSession::stop_result() const noexcept {
    return ((state_ != nullptr) && state_->ended) ? state_->stop_result : StopResult::kNotStopped;
}

void SshSession::stop() noexcept {
    stop_.store(true);
}

void SshSession::close() noexcept {
    if (state_ == nullptr) {
        return;
    }
    State& state{*state_};
    if ((state.listener != kNoSocket) || (state.client != kNoSocket) || (state.tunnel != nullptr) ||
        (state.buffers != nullptr)) {
        close_tunnel(TunnelState::kClosed);
    }
    if (state.session != nullptr) {
        // Closing politely may wait on the network: blocking again, with the session's timeout.
        ::libssh2_session_set_blocking(state.session, 1);
        ::libssh2_session_set_timeout(state.session, 2000L);
    }
    if (state.sftp != nullptr) {
        static_cast<void>(::libssh2_sftp_shutdown(state.sftp));
        state.sftp = nullptr;
    }
    if (state.channel != nullptr) {
        if (!state.channel_closed) {
            static_cast<void>(::libssh2_channel_close(state.channel));
        }
        static_cast<void>(::libssh2_channel_free(state.channel));
        state.channel = nullptr;
    }
    if (state.known != nullptr) {
        ::libssh2_knownhost_free(state.known);
        state.known = nullptr;
    }
    if (state.session != nullptr) {
        static_cast<void>(::libssh2_session_disconnect(state.session, "logwerk closed the connection"));
        static_cast<void>(::libssh2_session_free(state.session));
        state.session = nullptr;
    }
    close_socket(state.socket);
    state.check = HostKeyCheck::kUnknown;
}

}  // namespace logw
