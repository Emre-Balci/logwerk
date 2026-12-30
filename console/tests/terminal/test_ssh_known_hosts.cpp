// known_host_check(): a known_hosts file read as SshSession::connect() reads it, so no server is needed. A known
// host must stay known whatever ends the file's lines (libssh2 once lost a key's last character to the '\n' after it,
// and every host known before then looked changed and was refused).
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/terminal/ssh.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

// Made-up keys in base64, as known_hosts writes them: A and B differ only in their last character.
constexpr std::string_view kKeyA{"AAAAC3NzaC1lZDI1NTE5AAAAIOMqqnkVzrm0SdG6UOoqKLsabgH5C9okWi0dh2l9GKJl"};
constexpr std::string_view kKeyB{"AAAAC3NzaC1lZDI1NTE5AAAAIOMqqnkVzrm0SdG6UOoqKLsabgH5C9okWi0dh2l9GKJm"};
constexpr std::string_view kRsaKey{"AAAAB3NzaC1yc2EAAAADAQABAAABAQC7xYz"};

bool write_text(const std::string& path, const std::string& text) {
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text is written as its bytes.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto* const bytes{reinterpret_cast<const std::uint8_t*>(text.data())};
    return takt::is_ok(takt::write_file(path.c_str(), takt::Span<const std::uint8_t>{bytes, text.size()}, 0x1A4U));
}

/// A known_hosts file with a comment, a marker line, server on port 22 and 2222, and other with a comment after its
/// key, each line ended by @p newline; the last line without one when @p last_ended is false.
std::string known_hosts_text(const std::string& newline, const bool last_ended) {
    std::string text{"# known hosts" + newline};
    text.append("@cert-authority *.example.com ssh-rsa " + std::string{kRsaKey} + newline);
    text.append("server ssh-ed25519 " + std::string{kKeyA} + newline);
    text.append("[server]:2222 ssh-ed25519 " + std::string{kKeyA} + newline);
    text.append("other ssh-rsa " + std::string{kRsaKey} + " me@laptop");
    if (last_ended) {
        text.append(newline);
    }
    return text;
}

/// The checks every form of the file must pass.
void check_known_hosts(const std::string& path) {
    const std::string a{kKeyA};
    CHECK(logw::known_host_check(path, "server", 22U, "ssh-ed25519", a) == logw::HostKeyCheck::kKnown);
    CHECK(logw::known_host_check(path, "server", 2222U, "ssh-ed25519", a) == logw::HostKeyCheck::kKnown);
    CHECK(logw::known_host_check(path, "server", 22U, "ssh-ed25519", std::string{kKeyB}) ==
          logw::HostKeyCheck::kChanged);
    // A type the host is not known by, another host: unknown. (Another port is not checked: libssh2 also takes
    // the entry under the bare name for it.)
    CHECK(logw::known_host_check(path, "server", 22U, "ssh-rsa", std::string{kRsaKey}) == logw::HostKeyCheck::kUnknown);
    CHECK(logw::known_host_check(path, "nobody", 22U, "ssh-ed25519", a) == logw::HostKeyCheck::kUnknown);
    // The last line, with a comment after its key.
    CHECK(logw::known_host_check(path, "other", 22U, "rsa-sha2-512", std::string{kRsaKey}) ==
          logw::HostKeyCheck::kKnown);
}

}  // namespace

TEST_CASE(ssh_known_hosts_line_endings) {
    if (!logw::ssh_supported()) {
        return;
    }
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("known_hosts")};
    REQUIRE(write_text(path, known_hosts_text("\n", true)));  // As OpenSSH and logwerk write it.
    check_known_hosts(path);
    REQUIRE(write_text(path, known_hosts_text("\r\n", true)));
    check_known_hosts(path);
    REQUIRE(write_text(path, known_hosts_text("\n", false)));
    check_known_hosts(path);
}

TEST_CASE(ssh_known_hosts_missing_or_unknown_type) {
    if (!logw::ssh_supported()) {
        return;
    }
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("known_hosts")};
    const std::string a{kKeyA};
    CHECK(logw::known_host_check(path, "server", 22U, "ssh-ed25519", a) == logw::HostKeyCheck::kUnknown);
    REQUIRE(write_text(path, known_hosts_text("\n", true)));
    CHECK(logw::known_host_check(path, "server", 22U, "no-such-type", a) == logw::HostKeyCheck::kUnknown);
}
