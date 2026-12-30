// SshSession without libssh2 (LOGW_HAS_SSH is off): see ssh.hpp. Every connection reports kNotSupported.
#include "logw/terminal/ssh.hpp"

namespace logw {

struct SshSession::State final {};

bool ssh_supported() noexcept {
    return false;
}

HostKeyCheck known_host_check(const std::string& path, const std::string& host, const std::uint16_t port,
                              const std::string_view key_type, const std::string& key) noexcept {
    static_cast<void>(path);
    static_cast<void>(host);
    static_cast<void>(port);
    static_cast<void>(key_type);
    static_cast<void>(key);
    return HostKeyCheck::kUnknown;
}

std::string_view ssh_library_version() noexcept {
    return std::string_view{};
}

std::string_view ssh_crypto_library() noexcept {
    return std::string_view{};
}

SshSession::SshSession() noexcept : state_{} {}

SshSession::~SshSession() {
    close();
}

takt::Status SshSession::connect(const SshSettings& settings, HostKey& key) noexcept {
    static_cast<void>(settings);
    static_cast<void>(key);
    return takt::Status::kNotSupported;
}

takt::Status SshSession::run(const SshSettings& settings, const bool remember_host) noexcept {
    static_cast<void>(settings);
    static_cast<void>(remember_host);
    return takt::Status::kNotRunning;
}

takt::Status SshSession::send_file(const SshSettings& settings, const bool remember_host, const std::string& local_path,
                                   const std::string& remote_path, FileTransfer& progress,
                                   std::string& error) noexcept {
    static_cast<void>(settings);
    static_cast<void>(remember_host);
    static_cast<void>(local_path);
    static_cast<void>(remote_path);
    progress.copied.store(0U);
    progress.total.store(0U);
    error.clear();
    return takt::Status::kNotRunning;
}

takt::Status SshSession::receive_file(const SshSettings& settings, const bool remember_host,
                                      const std::string& remote_path, const std::string& local_path,
                                      const std::uint64_t max_bytes, FileTransfer& progress,
                                      std::string& error) noexcept {
    static_cast<void>(settings);
    static_cast<void>(remember_host);
    static_cast<void>(remote_path);
    static_cast<void>(local_path);
    static_cast<void>(max_bytes);
    progress.copied.store(0U);
    progress.total.store(0U);
    error.clear();
    return takt::Status::kNotRunning;
}

takt::Status SshSession::open_sftp(const SshSettings& settings, const bool remember_host) noexcept {
    static_cast<void>(settings);
    static_cast<void>(remember_host);
    return takt::Status::kNotRunning;
}

takt::Status SshSession::list_folder(const std::string& path, RemoteFolder& folder) noexcept {
    static_cast<void>(path);
    folder = RemoteFolder{};
    return takt::Status::kNotRunning;
}

takt::Status SshSession::open_tunnel(const std::string& remote_host, const std::uint16_t remote_port,
                                     std::uint16_t& local_port) noexcept {
    static_cast<void>(remote_host);
    static_cast<void>(remote_port);
    local_port = 0U;
    return takt::Status::kNotRunning;
}

takt::Status SshSession::open_stdio_tunnel(std::uint16_t& local_port) noexcept {
    local_port = 0U;
    return takt::Status::kNotRunning;
}

void SshSession::set_tunnel_peer_check(const TunnelPeerCheck check, void* const context) noexcept {
    peer_check_ = check;
    peer_context_ = context;
}

takt::Status SshSession::listen_for_tunnel(const std::string& remote_host, const std::uint16_t remote_port,
                                           std::uint16_t& local_port) noexcept {
    static_cast<void>(remote_host);
    static_cast<void>(remote_port);
    local_port = 0U;
    return takt::Status::kNotRunning;
}

void SshSession::drop_standard_output() noexcept {}

bool SshSession::move_tunnel() noexcept {
    return false;
}

void SshSession::close_tunnel(const TunnelState state) noexcept {
    tunnel_state_.store(static_cast<std::uint8_t>(state));
}

takt::Status SshSession::read(const takt::Span<char> out, std::size_t& count, bool& ended,
                              const std::chrono::milliseconds timeout) noexcept {
    static_cast<void>(out);
    static_cast<void>(timeout);
    count = 0U;
    ended = true;
    return takt::Status::kNotRunning;
}

std::int32_t SshSession::exit_status() const noexcept {
    return -1;
}

std::string SshSession::exit_signal() const noexcept {
    return std::string{};
}

SshSession::StopResult SshSession::stop_result() const noexcept {
    return StopResult::kNotStopped;
}

void SshSession::stop() noexcept {
    stop_.store(true);
}

void SshSession::close() noexcept {
    state_.reset();
}

}  // namespace logw
