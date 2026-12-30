/// @file ssh.hpp
/// @brief A command run on another machine over SSH, whose output logwerk shows, a file copied to or from it by SCP,
///        and its folders listed by SFTP (libssh2, external/libssh2).
///
/// The steps, each on the caller's reading thread (they block on the network):
/// @code
///   logw::SshSession session{};
///   logw::HostKey key{};
///   status = session.connect(settings, key);           // TCP and the SSH handshake; the server's key checked
///   // key.check: kKnown → go on; kUnknown → ask the user (fingerprint), go on with remember = their answer;
///   // kChanged → refuse (someone may be in the middle).
///   status = session.run(settings, remember);           // log in with the password, run settings.command
///   status = read_session(session, splitter, format, inbox, stop);   // its output into the inbox, to its end;
///   // stop (any thread) ends the command on the server first (TERM, then KILL), then the reading
/// @endcode
/// A file is copied the same way, with send_file() (or receive_file(), the other way) instead of run() and
/// read_session():
/// @code
///   status = session.send_file(settings, remember, "logs/app.log", remote_file_path("/tmp", "logs/app.log"),
///                              progress, error);   // progress.copied / progress.total, read by any thread
/// @endcode
/// Its folders are listed with open_sftp() after connect(), then list_folder() as often as needed on the same
/// connection, until close().
/// A command can also have a tunnel: after run(), open_tunnel() gives a port on this machine whose connection read()
/// carries to a port the server reaches (gdb here talking to the gdbserver the command started: gdb.hpp).
/// Built only with LOGW_HAS_SSH (the top-level CMakeLists.txt); without it ssh_supported() is false and
/// connect() returns kNotSupported. Consumer side; not for real-time threads.
///
/// The password is used for one login and then overwritten in SshSettings (clear_password()); it is never
/// written to a file or a log. Host keys are checked against, and accepted keys added to, the user's
/// known_hosts file of OpenSSH (~/.ssh/known_hosts; %USERPROFILE%\.ssh\known_hosts on Windows), as OpenSSH does:
/// the handshake prefers the key types known_hosts has for the host, only keys of the same type are compared, and an
/// accepted key is appended (the file is never rewritten).

#ifndef LOGW_TERMINAL_SSH_HPP
#define LOGW_TERMINAL_SSH_HPP

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "logw/log/inbox.hpp"
#include "logw/log/line_format.hpp"
#include "logw/terminal/process.hpp"
#include "logw/terminal/tail.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// Limits of SshSettings.
inline constexpr std::size_t kMaxHostBytes{253U};
inline constexpr std::size_t kMaxUserBytes{64U};
inline constexpr std::size_t kMaxPasswordBytes{256U};

/// How long connect() waits for the TCP connection and each step of the handshake and login.
inline constexpr std::chrono::milliseconds kSshTimeout{10000};

/// After stop(): how long the command has after TERM before KILL, and after KILL before the terminal is hung up.
inline constexpr std::chrono::milliseconds kStopGrace{1000};

/// Longest path of a file copied to the server (send_file()), in bytes.
inline constexpr std::size_t kMaxRemotePathBytes{4096U};
/// The bytes send_file() reads from the file and sends at a time.
inline constexpr std::size_t kScpChunkBytes{32768U};

/// Most entries list_folder() gives of one folder.
inline constexpr std::size_t kMaxRemoteEntries{4096U};
/// Most symbolic links list_folder() follows in one folder, to tell a link to a folder from one to a file (one
/// request each); the others are listed as files.
inline constexpr std::size_t kMaxFollowedLinks{256U};

/// The bytes a tunnel (SshSession::open_tunnel()) holds for each way at a time.
inline constexpr std::size_t kTunnelBufferBytes{65536U};

/// How a tunnel is doing (SshSession::open_tunnel()).
enum class TunnelState : std::uint8_t {
    kNone,        ///< No tunnel.
    kListening,   ///< Waiting for the connection on this machine.
    kConnecting,  ///< Connected here; the server is asked for the channel.
    kOpen,        ///< The bytes go both ways.
    kClosed,      ///< One side ended it (the other was then ended), or the session closed.
    kRefused,     ///< The server refused to forward (its sshd's AllowTcpForwarding, or nothing listens at the
                  ///< port); the connection here was closed.
};

struct SshSettings final {
    std::string host{};       ///< A name or an IPv4/IPv6 address; 1 … kMaxHostBytes bytes, no spaces.
    std::uint16_t port{22U};  ///< 1 … 65535.
    std::string user{};       ///< 1 … kMaxUserBytes bytes, no spaces.
    std::string password{};   ///< 0 … kMaxPasswordBytes bytes; empty: only the keys of ssh-agent are tried.
    std::string command{};    ///< Run by the user's shell on the server; 1 … kMaxCommandBytes bytes, no line break.
    /// The command's standard input and output carry a tunnel (SshSession::open_stdio_tunnel(): gdbserver's "-"):
    /// run() then asks no pseudo-terminal, and read() gives the command's standard error only.
    bool stdio_tunnel{false};
};

/// Overwrites the password's bytes with zeros (its whole capacity: wipe(), credentials.hpp), then empties it.
void clear_password(SshSettings& settings) noexcept;

/// @return kOk; kInvalidArgument naming nothing more (the GUI says which field) for a field outside its limits.
[[nodiscard]] takt::Status check_settings(const SshSettings& settings) noexcept;

/// check_settings() without the command: what logging in needs (send_file()).
[[nodiscard]] takt::Status check_login(const SshSettings& settings) noexcept;

/// The path on the server of the local file @p local_path copied into the server's folder @p folder: the file's
/// name (the part of @p local_path after its last '/' or '\\') after @p folder and a '/' (none when @p folder is
/// empty or already ends with one). An empty folder is the user's home folder (the path is then relative to it).
/// Examples: ("/tmp", "C:\\logs\\app.log") → "/tmp/app.log"; ("", "app.log") → "app.log"; ("up/", "a/b") → "up/b".
[[nodiscard]] std::string remote_file_path(const std::string& folder, const std::string& local_path) noexcept;

/// Whether @p path can be given to send_file(): 1 … kMaxRemotePathBytes bytes, without '\0', '\r' or '\n' (the
/// SCP protocol sends the name on a line), and not ending in '/' (it names a file).
[[nodiscard]] bool valid_remote_path(const std::string& path) noexcept;

/// The path of @p name in the server's folder @p folder: @p folder, a '/' (none when it is empty or already ends with
/// one), and @p name. Examples: ("/home/me", "a.log") → "/home/me/a.log"; ("/", "etc") → "/etc"; ("", "a") → "a".
[[nodiscard]] std::string join_remote_path(const std::string& folder, const std::string& name) noexcept;

/// The folder that holds the server's @p path, its '/' at the end ignored: "/home/me/a.log" → "/home/me";
/// "/home/" → "/"; "/" → "/"; "a.log" → "" (the home folder); "logs/a.log" → "logs"; "" → "".
[[nodiscard]] std::string remote_parent(const std::string& path) noexcept;

/// One entry of a folder on the server (SshSession::list_folder()).
struct RemoteEntry final {
    std::string name{};         ///< Its name in the folder, as the server sent it.
    bool folder{false};         ///< A folder, or a symbolic link to one.
    bool link{false};           ///< A symbolic link.
    std::uint64_t size{0U};     ///< Its size in bytes (0 when the server did not say).
    std::int64_t modified{-1};  ///< When it last changed, in Unix seconds; -1 when the server did not say.
};

/// A folder of the server, listed.
struct RemoteFolder final {
    std::string path{};                  ///< Its full path ("/home/me").
    std::vector<RemoteEntry> entries{};  ///< In sort_remote_entries()'s order, without "." and "..".
    bool more{false};                    ///< It has more than kMaxRemoteEntries entries: only that many are listed.
};

/// Sorts @p entries for a list: the folders first, then the rest, each by name — ASCII letters compared without
/// their case, then byte by byte.
void sort_remote_entries(std::vector<RemoteEntry>& entries) noexcept;

/// The progress of SshSession::send_file() and receive_file(), read by any thread while they run.
struct FileTransfer final {
    std::atomic<std::uint64_t> total{0U};   ///< The file's size, set before its first byte is copied.
    std::atomic<std::uint64_t> copied{0U};  ///< The bytes sent (or received) so far.
};

enum class HostKeyCheck : std::uint8_t {
    kKnown,    ///< known_hosts has this host with this key.
    kUnknown,  ///< known_hosts has no key of this type for this host (first connection): ask the user.
    kChanged,  ///< known_hosts has another key of the same type for this host: refuse.
};

/// The server's key, as connect() found it.
struct HostKey final {
    HostKeyCheck check{HostKeyCheck::kUnknown};
    std::string type{};         ///< e.g. "ssh-ed25519", "ecdsa-sha2-nistp256", "ssh-rsa"
    std::string fingerprint{};  ///< "SHA256:" and the base64 of the key's SHA-256, without '=' (as OpenSSH shows it)
    /// With kUnknown: known_hosts has this host with a key of another type (the server shows a type it was not
    /// known by — or another machine answers in its place): worth telling the user before they accept.
    bool other_type_known{false};
};

/// How the known_hosts file at @p path, read as SshSession::connect() reads it, knows @p host at @p port with the
/// key @p key of type @p key_type ("ssh-ed25519", "ecdsa-sha2-nistp256", "ssh-rsa", …), in base64 as the file
/// writes it: kKnown (that key), kChanged (another key of that type) or kUnknown (no key of that type for the host,
/// no file, an unknown type, or no SSH in this build).
[[nodiscard]] HostKeyCheck known_host_check(const std::string& path, const std::string& host, std::uint16_t port,
                                            std::string_view key_type, const std::string& key) noexcept;

/// Asked by a tunnel (SshSession::set_tunnel_peer_check()) about each connection it takes on this machine: whether
/// the program that connected from 127.0.0.1:@p client_port to the tunnel's 127.0.0.1:@p server_port is the one
/// the tunnel is for (ChildProcess::owns_connection()). Runs on the reading thread.
using TunnelPeerCheck = bool (*)(std::uint16_t client_port, std::uint16_t server_port, void* context) noexcept;

/// true when logwerk was built with libssh2.
[[nodiscard]] bool ssh_supported() noexcept;

/// libssh2's version as the library reports it (e.g. "1.11.1"); "" without libssh2.
[[nodiscard]] std::string_view ssh_library_version() noexcept;

/// The crypto library libssh2 was built with: "OpenSSL", "Windows CNG", "libgcrypt", "mbedTLS" or "OS/400"; ""
/// without libssh2 or for one it does not name.
[[nodiscard]] std::string_view ssh_crypto_library() noexcept;

/// One SSH connection running one command. Not thread-safe: one thread uses it (stop() is the exception).
class SshSession final {
public:
    SshSession() noexcept;
    /// close().
    ~SshSession();
    SshSession(const SshSession&) = delete;
    SshSession(SshSession&&) = delete;
    SshSession& operator=(const SshSession&) = delete;
    SshSession& operator=(SshSession&&) = delete;

    /// Resolves settings.host, connects to settings.port within kSshTimeout, does the SSH handshake, and checks
    /// the server's key against known_hosts into @p key.
    /// @return kOk (whatever key.check is); kNotSupported without libssh2, or when the server and this build share
    ///         no key exchange, host key type or cipher (the Windows build has no Ed25519: a server with only an
    ///         Ed25519 host key is refused); kInvalidArgument (check_login(): the command is not needed yet);
    ///         kNotFound if the name does not resolve; kTimeout; kDisconnected if the connection is refused or
    ///         lost; kSystemError for a failed handshake. On error the session is closed.
    [[nodiscard]] takt::Status connect(const SshSettings& settings, HostKey& key) noexcept;

    /// After connect() — and only when its key.check was kKnown, or kUnknown and the user accepted it — adds the
    /// key to known_hosts if @p remember_host (kUnknown only), logs in as settings.user (the password, by the
    /// "password" method or else "keyboard-interactive"; with an empty password, the keys of a running ssh-agent),
    /// and runs settings.command with its standard error merged into its output -- in a pseudo-terminal of type
    /// "dumb" (1000 columns) when the server grants one, as `ssh -t` does: the command then writes its lines as they
    /// come instead of in blocks, and hanging up that terminal ends it and what it started (stop()). A server that
    /// refuses a terminal runs the command without one. With settings.stdio_tunnel there is no terminal and no
    /// merging: the command's standard output and input are open_stdio_tunnel()'s, and read() gives its standard
    /// error.
    /// @return kOk; kNotRunning without a connect(); kPermissionDenied if the key changed (it never logs in then)
    ///         or the login was refused; kTimeout; kDisconnected; kSystemError. On error the session is closed.
    [[nodiscard]] takt::Status run(const SshSettings& settings, bool remember_host) noexcept;

    /// After connect(), as for run(): logs in as run() does (only check_login()'s fields are used), then copies the
    /// local file @p local_path (UTF-8) to @p remote_path on the server by SCP — the server's `scp -t`, as
    /// `scp file host:path` does: mode 0644, the time of the copy, an existing file of that name replaced; a
    /// relative @p remote_path is relative to the user's home folder. The file is read and sent kScpChunkBytes at a
    /// time, @p progress updated after each; stop() (any thread) ends the copy after the chunk being sent, and the
    /// server keeps what it got (an incomplete file). The connection is closed at the end, whatever happened.
    /// @param[out] error the server's own words when it refused the copy (e.g. "scp: /no/such: No such file or
    ///             directory"), else empty.
    /// @return kOk once the server has the whole file; kNotRunning without a connect(); kInvalidArgument for a bad
    ///         @p remote_path (valid_remote_path()) or setting; the local file's errors (kNotFound, …); run()'s login
    ///         errors; kSystemError when the server refused the copy or could not write the file (@p error says
    ///         why: its scp's message, or its exit status); kOutOfRange when the file
    ///         got shorter while it was sent; kInterrupted after stop(); kTimeout; kDisconnected.
    [[nodiscard]] takt::Status send_file(const SshSettings& settings, bool remember_host, const std::string& local_path,
                                         const std::string& remote_path, FileTransfer& progress,
                                         std::string& error) noexcept;

    /// After connect(), as send_file(): logs in, then copies the file @p remote_path on the server (relative: to the
    /// user's home folder) to the local file @p local_path (UTF-8) by SCP — the server's `scp -f`, as
    /// `scp host:path file` does. The bytes go into "<local_path>.part", which replaces @p local_path (any file
    /// there) only once the whole file has come; on any error or stop() it is removed, so @p local_path is never
    /// left half written. kScpChunkBytes at a time, @p progress updated after each. The connection is closed at the
    /// end, whatever happened.
    /// @param max_bytes the largest file it takes (0: any size); a larger one is refused before any of it is
    ///        copied (progress.total still says its size).
    /// @param[out] error the server's own words when it refused (e.g. "scp: /no/such: No such file or directory").
    /// @return kOk once @p local_path holds the whole file; kNotRunning without a connect(); kInvalidArgument for
    ///         a bad @p remote_path (valid_remote_path()), an empty @p local_path, or a setting; run()'s login
    ///         errors; kSystemError when the server refused (@p error says why: a missing file, a folder, …);
    ///         kResourceLimit for a file larger than @p max_bytes; the local file's errors (kPermissionDenied,
    ///         kNotFound for a missing folder, …); kInterrupted after stop(); kTimeout; kDisconnected.
    [[nodiscard]] takt::Status receive_file(const SshSettings& settings, bool remember_host,
                                            const std::string& remote_path, const std::string& local_path,
                                            std::uint64_t max_bytes, FileTransfer& progress,
                                            std::string& error) noexcept;

    /// After connect(), as run(): logs in as run() does (only check_login()'s fields are used), then starts SFTP on
    /// the server (its "sftp" subsystem, as `sftp host` uses), which list_folder() needs. The connection then stays
    /// open, for as many listings as needed, until close().
    /// @return kOk; kNotRunning without a connect(); run()'s login errors; kNotSupported when the server offers no
    ///         SFTP (SCP may still work: it is another program on the server); kTimeout; kDisconnected. On error the
    ///         session is closed.
    [[nodiscard]] takt::Status open_sftp(const SshSettings& settings, bool remember_host) noexcept;

    /// After open_sftp(): lists the server's folder @p path (empty: the user's home folder; a relative path is from
    /// it) into @p folder — its full path, and its entries (at most kMaxRemoteEntries) with the symbolic links among
    /// them followed (at most kMaxFollowedLinks) to tell folders from files. Blocks, with kSshTimeout for each
    /// request.
    /// @return kOk; kNotRunning without open_sftp(); kInvalidArgument for a path longer than kMaxRemotePathBytes or
    ///         with '\0', '\r' or '\n', or one that is not a folder; kNotFound when there is no such folder;
    ///         kPermissionDenied; kSystemError for another refusal of the server; kTimeout or kDisconnected (the
    ///         session is then closed).
    [[nodiscard]] takt::Status list_folder(const std::string& path, RemoteFolder& folder) noexcept;

    /// After run(), on the reading thread: listens on this machine's 127.0.0.1, on a port the system picks
    /// (@p local_port), for one TCP connection, which read() then carries through this SSH connection to
    /// @p remote_host:@p remote_port as the server reaches them (a "direct-tcpip" channel, as `ssh -L` makes): gdb
    /// here reaches the gdbserver that run()'s command started (gdb.hpp). From then on every read() also accepts
    /// that connection (the first only: the listening socket is closed then), opens the channel, and moves the bytes
    /// both ways without blocking, at most kTunnelBufferBytes held each way; and its wait ends as soon as any of them
    /// can move, so the tunnel adds no delay of read()'s timeout. When one side ends (its connection closed, the
    /// channel's end of file), what the other side was owed is passed on, then both are closed (kClosed). One tunnel
    /// per run(); close() ends it.
    /// @return kOk with @p local_port; kNotRunning without run() or after the command's end; kAlreadyRunning if this
    ///         run() has had a tunnel; kInvalidArgument for an empty @p remote_host (or one longer than
    ///         kMaxHostBytes) or a port 0; kSystemError if this machine's socket could not be made.
    [[nodiscard]] takt::Status open_tunnel(const std::string& remote_host, std::uint16_t remote_port,
                                           std::uint16_t& local_port) noexcept;

    /// open_tunnel() for a command run with SshSettings::stdio_tunnel: the connection taken here is carried to the
    /// command's own standard input and output (gdbserver's "-": nothing listens on the server, so no other user
    /// there can reach it). When the connection here ends, the command's input is ended (its end of file). The
    /// command's standard output read before a connection was taken, or after it ended, is dropped.
    /// @return as open_tunnel(); kInvalidArgument when run() was not given stdio_tunnel.
    [[nodiscard]] takt::Status open_stdio_tunnel(std::uint16_t& local_port) noexcept;

    /// Before run(): each connection a tunnel takes is accepted only when @p check says it comes from the program
    /// the tunnel is for (gdb here); any other is closed at once, and the tunnel goes on listening. nullptr (the
    /// default) accepts the first connection, whoever made it. @p context must outlive the session's run.
    void set_tunnel_peer_check(TunnelPeerCheck check, void* context) noexcept;

    /// Any thread: connections the tunnel closed because @p check refused them (set_tunnel_peer_check()).
    [[nodiscard]] std::uint32_t refused_connections() const noexcept {
        return refused_connections_.load();
    }

    /// Any thread: how the tunnel is doing (kNone before open_tunnel(), and again after the next connect()).
    [[nodiscard]] TunnelState tunnel_state() const noexcept {
        return static_cast<TunnelState>(tunnel_state_.load());
    }

    /// Reads the command's output: waits at most @p timeout for bytes, then copies at most out.size() of them.
    /// After stop() it first ends the command on the server, still reading what it writes meanwhile:
    /// 1. it sends the command's process group the signal TERM (the SSH "signal" request: OpenSSH servers obey it
    ///    since 7.9, except for root logins before OpenSSH 9) and an end of input;
    /// 2. if the output has not ended kStopGrace later, it sends KILL the same way;
    /// 3. if it has still not ended kStopGrace after that, it closes the channel: with a pseudo-terminal the server
    ///    then hangs it up, which ends the command and what it started (SIGHUP; stop_result() kHungUp); without
    ///    one it gives up (kGaveUp: the command may still run on the server). ended is reported either way.
    /// @return kOk with @p count (0 when none came in time) and @p ended (the command's output has ended; then
    ///         exit_status() or exit_signal() is known); kNotRunning without run(); kDisconnected if the connection
    ///         was lost.
    [[nodiscard]] takt::Status read(takt::Span<char> out, std::size_t& count, bool& ended,
                                    std::chrono::milliseconds timeout) noexcept;

    /// The command's exit status once read() reported its end; -1 before, or when the server did not say (a
    /// command ended by a signal has none: see exit_signal()).
    [[nodiscard]] std::int32_t exit_status() const noexcept;

    /// The signal that ended the command, as the server names it ("TERM", "KILL", …), once read() reported its
    /// end; empty when it exited by itself or the server did not say.
    [[nodiscard]] std::string exit_signal() const noexcept;

    /// How a stop() went, once read() reported the end.
    enum class StopResult : std::uint8_t {
        kNotStopped,  ///< stop() was not called: the command ended by itself.
        kEnded,       ///< The command ended after TERM or KILL.
        kHungUp,      ///< It did not end after the signals: its terminal was hung up (SIGHUP) as the channel closed.
        kGaveUp,      ///< Neither the signals nor a terminal ended it: the connection is closed anyway.
    };
    [[nodiscard]] StopResult stop_result() const noexcept;

    /// Any thread: asks the reading thread to end the command and then the connection (see read()), or
    /// send_file() or receive_file() to end the copy.
    void stop() noexcept;

    /// Closes the channel, the session and the connection. Safe to call twice.
    void close() noexcept;

private:
    /// run()'s first part, also send_file()'s: the host key remembered, then the login.
    [[nodiscard]] takt::Status log_in(const SshSettings& settings, bool remember_host) noexcept;

    /// Both open_tunnel()s once checked: the buffers and the listener on this machine.
    [[nodiscard]] takt::Status listen_for_tunnel(const std::string& remote_host, std::uint16_t remote_port,
                                                 std::uint16_t& local_port) noexcept;
    /// With stdio_tunnel and no connection to take it: reads and drops what the command wrote to its output.
    void drop_standard_output() noexcept;

    /// The tunnel's step in read(): moves what can move without blocking. @return whether anything moved.
    bool move_tunnel() noexcept;
    /// Ends the tunnel (its sockets and channel); tunnel_state() becomes @p next.
    void close_tunnel(TunnelState next) noexcept;

    struct State;
    std::unique_ptr<State> state_;
    std::atomic<bool> stop_{false};
    std::atomic<std::uint8_t> tunnel_state_{0U};  // A TunnelState.
    std::atomic<std::uint32_t> refused_connections_{0U};
    TunnelPeerCheck peer_check_{nullptr};
    void* peer_context_{nullptr};
};

/// Reads @p session's output with read() (in waits of at most 100 ms) until it ends or an error, splitting it with
/// @p splitter; each line goes into @p inbox with read_line(format, line)'s level and message and the time
/// unix_now_ms() — as read_stream() does for a file. When @p stop becomes true it calls session.stop() and goes on
/// reading, so the command is ended on the server first and its last lines still arrive (at most 2 × kStopGrace
/// more). At the end the unfinished line is passed (splitter.finish()).
/// @return kOk at the end of the output (also after a stop); read()'s error otherwise.
[[nodiscard]] takt::Status read_session(SshSession& session, LineSplitter& splitter, const LineFormat& format,
                                        LineInbox& inbox, const std::atomic<bool>& stop) noexcept;

/// read_session(), with each line given to @p handler (with @p context) instead of read_line() and an inbox — its
/// '\r's at the end taken out, as read_session() does — for a caller that sorts the lines itself (a debugging run,
/// gdb.hpp). @p handler runs on this (the reading) thread, between two read()s, so it may call open_tunnel().
/// @pre handler != nullptr
[[nodiscard]] takt::Status read_session_lines(SshSession& session, LineSplitter& splitter, LineHandler handler,
                                              void* context, const std::atomic<bool>& stop) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_SSH_HPP
