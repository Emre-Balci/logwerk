// SshSession::send_file(), receive_file(), list_folder() and their helpers. The copies and the listings need a server:
// they run only when the environment variable
// LOGW_TEST_SSH is "<host>:<port>:<user>" of a server this machine shares its files with (a local sshd), whose
// login works without a password (ssh-agent's keys); otherwise those tests return at once.
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "logw/terminal/ssh.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/file.hpp"
#include "takt/file/whole_file.hpp"
#include "takt/protocol/text.hpp"
#include "temp_directory.hpp"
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

std::vector<std::uint8_t> pattern(const std::size_t size) {
    std::vector<std::uint8_t> bytes(size);
    std::uint32_t state{12345U};
    for (std::uint8_t& byte : bytes) {
        state = (state * 1103515245U) + 12345U;
        byte = static_cast<std::uint8_t>(state >> 24U);
    }
    return bytes;
}

bool write_bytes(const std::string& path, const std::vector<std::uint8_t>& bytes) {
    return takt::is_ok(
        takt::write_file(path.c_str(), takt::Span<const std::uint8_t>{bytes.data(), bytes.size()}, 0x1A4U));
}

std::vector<std::uint8_t> read_bytes(const std::string& path, const std::size_t most) {
    std::vector<std::uint8_t> bytes(most + 1U);
    const takt::Result<std::size_t> count{
        takt::read_file(path.c_str(), takt::Span<std::uint8_t>{bytes.data(), bytes.size()})};
    bytes.resize(count.has_value() ? count.value() : 0U);
    return bytes;
}

/// Connects to @p settings (any host key) and copies @p remote to @p local.
takt::Status fetch(logw::SshSession& session, const logw::SshSettings& settings, const std::string& remote,
                   const std::string& local, logw::FileTransfer& progress, std::string& error) {
    logw::HostKey key{};
    const takt::Status connected{session.connect(settings, key)};
    if (!takt::is_ok(connected)) {
        return connected;
    }
    return session.receive_file(settings, false, remote, local, 0U, progress, error);
}

bool exists(const std::string& path) {
    const takt::Result<bool> found{takt::file_exists(path.c_str())};
    return found.has_value() && found.value();
}

/// Connects to @p settings (any host key) and copies @p local to @p remote.
takt::Status copy(logw::SshSession& session, const logw::SshSettings& settings, const std::string& local,
                  const std::string& remote, logw::FileTransfer& progress, std::string& error) {
    logw::HostKey key{};
    const takt::Status connected{session.connect(settings, key)};
    if (!takt::is_ok(connected)) {
        return connected;
    }
    return session.send_file(settings, false, local, remote, progress, error);
}

}  // namespace

TEST_CASE(ssh_remote_file_path) {
    CHECK(logw::remote_file_path("/tmp", "C:\\logs\\app.log") == "/tmp/app.log");
    CHECK(logw::remote_file_path("", "app.log") == "app.log");
    CHECK(logw::remote_file_path("up/", "a/b") == "up/b");
    CHECK(logw::remote_file_path("~x", "/home/me/my file.txt") == "~x/my file.txt");
    CHECK(logw::valid_remote_path("/tmp/app.log"));
    CHECK(logw::valid_remote_path("my file.txt"));
    CHECK(!logw::valid_remote_path(""));
    CHECK(!logw::valid_remote_path("/tmp/"));
    CHECK(!logw::valid_remote_path("a\nb"));
    CHECK(!logw::valid_remote_path(std::string(logw::kMaxRemotePathBytes + 1U, 'a')));
    CHECK(logw::valid_remote_path(std::string(logw::kMaxRemotePathBytes, 'a')));
}

TEST_CASE(ssh_check_login_needs_no_command) {
    logw::SshSettings settings{};
    settings.host = "example.org";
    settings.user = "me";
    CHECK(logw::check_login(settings) == takt::Status::kOk);
    CHECK(logw::check_settings(settings) == takt::Status::kInvalidArgument);  // No command.
    settings.command = "true";
    CHECK(logw::check_settings(settings) == takt::Status::kOk);
    settings.user = "m e";
    CHECK(logw::check_login(settings) == takt::Status::kInvalidArgument);
}

TEST_CASE(ssh_send_file_without_a_connection) {
    logw::SshSession session{};
    logw::FileTransfer progress{};
    std::string error{"old"};
    CHECK(session.send_file(logw::SshSettings{}, false, "a", "b", progress, error) == takt::Status::kNotRunning);
    CHECK(error.empty());
    error = "old";
    CHECK(session.receive_file(logw::SshSettings{}, false, "a", "b", 0U, progress, error) == takt::Status::kNotRunning);
    CHECK(error.empty());
    logw::RemoteFolder folder{};
    folder.path = "old";
    CHECK(session.list_folder("", folder) == takt::Status::kNotRunning);
    CHECK(folder.path.empty());
    CHECK(session.open_sftp(logw::SshSettings{}, false) == takt::Status::kNotRunning);
}

TEST_CASE(ssh_remote_paths) {
    CHECK(logw::join_remote_path("/home/me", "a.log") == "/home/me/a.log");
    CHECK(logw::join_remote_path("/home/me/", "a.log") == "/home/me/a.log");
    CHECK(logw::join_remote_path("/", "etc") == "/etc");
    CHECK(logw::join_remote_path("", "a") == "a");
    CHECK(logw::remote_parent("/home/me/a.log") == "/home/me");
    CHECK(logw::remote_parent("/home/") == "/");
    CHECK(logw::remote_parent("/home") == "/");
    CHECK(logw::remote_parent("/") == "/");
    CHECK(logw::remote_parent("//") == "/");
    CHECK(logw::remote_parent("a.log").empty());
    CHECK(logw::remote_parent("logs/a.log") == "logs");
    CHECK(logw::remote_parent("").empty());
}

TEST_CASE(ssh_sort_remote_entries) {
    std::vector<logw::RemoteEntry> entries{};
    const auto add = [&entries](const char* const name, const bool folder) {
        logw::RemoteEntry entry{};
        entry.name = name;
        entry.folder = folder;
        entries.push_back(entry);
    };
    add("b.log", false);
    add("Zeta", true);
    add("a.log", false);
    add("B.log", false);
    add("alpha", true);
    add("a", false);
    logw::sort_remote_entries(entries);
    REQUIRE(entries.size() == 6U);
    CHECK(entries[0U].name == "alpha");  // Folders first, by name without case.
    CHECK(entries[1U].name == "Zeta");
    CHECK(entries[2U].name == "a");  // A shorter name first.
    CHECK(entries[3U].name == "a.log");
    CHECK(entries[4U].name == "B.log");  // The same letters: by byte ('B' before 'b').
    CHECK(entries[5U].name == "b.log");
}

TEST_CASE(ssh_send_file_to_a_test_server) {
    logw::SshSettings settings{};
    if (!test_server(settings) || !logw::ssh_supported()) {
        return;  // No server to copy to.
    }
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string local{directory.entry("data.bin")};
    const std::vector<std::uint8_t> bytes{pattern((3U * logw::kScpChunkBytes) + 123U)};
    REQUIRE(write_bytes(local, bytes));

    // The whole file, into another name: the server's file is this machine's.
    const std::string remote{directory.entry("copy.bin")};
    logw::SshSession session{};
    logw::FileTransfer progress{};
    std::string error{};
    CHECK(copy(session, settings, local, remote, progress, error) == takt::Status::kOk);
    CHECK(error.empty());
    CHECK(progress.total.load() == bytes.size());
    CHECK(progress.copied.load() == bytes.size());
    CHECK(read_bytes(remote, bytes.size()) == bytes);

    // An empty file.
    const std::string empty{directory.entry("empty.bin")};
    REQUIRE(write_bytes(empty, std::vector<std::uint8_t>{}));
    CHECK(copy(session, settings, empty, directory.entry("empty-copy.bin"), progress, error) == takt::Status::kOk);
    CHECK(progress.total.load() == 0U);

    // A folder that does not exist on the server: refused, in the server's words.
    CHECK(copy(session, settings, local, directory.entry("missing") + "/copy.bin", progress, error) !=
          takt::Status::kOk);
    CHECK(!error.empty());

    // A local file that does not exist.
    CHECK(copy(session, settings, directory.entry("nothing.bin"), remote, progress, error) == takt::Status::kNotFound);
}

TEST_CASE(ssh_send_file_stops) {
    logw::SshSettings settings{};
    if (!test_server(settings) || !logw::ssh_supported()) {
        return;
    }
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string local{directory.entry("big.bin")};
    REQUIRE(write_bytes(local, pattern(64U * 1024U * 1024U)));
    logw::SshSession session{};
    logw::FileTransfer progress{};
    std::string error{};
    takt::Status status{takt::Status::kOk};
    std::thread copier{
        [&]() noexcept { status = copy(session, settings, local, directory.entry("big-copy.bin"), progress, error); }};
    // Stopped once some of it has gone (bounded: at most 30 s of waiting).
    for (std::uint32_t i{0U}; (i < 3000U) && (progress.copied.load() == 0U); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    session.stop();
    copier.join();
    CHECK(status == takt::Status::kInterrupted);
    CHECK(progress.copied.load() < progress.total.load());
}

// send_file() needs no command: connect() checks only the login's fields (it used to want a command too, so a copy
// always failed with kInvalidArgument).
TEST_CASE(ssh_connect_needs_no_command) {
    if (!logw::ssh_supported()) {
        return;
    }
    logw::SshSettings settings{};
    settings.host = "127.0.0.1";
    settings.port = 1U;  // Nothing listens there: the connection is refused.
    settings.user = "me";
    logw::SshSession session{};
    logw::HostKey key{};
    const takt::Status status{session.connect(settings, key)};
    CHECK(status != takt::Status::kInvalidArgument);
    CHECK(status != takt::Status::kOk);
    settings.user.clear();
    CHECK(session.connect(settings, key) == takt::Status::kInvalidArgument);
}

// The About window's libssh2 row: both names, or neither without libssh2.
TEST_CASE(ssh_library_names) {
    CHECK(logw::ssh_library_version().empty() == !logw::ssh_supported());
    CHECK(logw::ssh_crypto_library().empty() == !logw::ssh_supported());
    if (logw::ssh_supported()) {
        CHECK(logw::ssh_library_version().find('.') != std::string_view::npos);
#if defined(_WIN32)
        CHECK(logw::ssh_crypto_library() == "Windows CNG");
#else
        CHECK(logw::ssh_crypto_library() == "OpenSSL");
#endif
    }
}

TEST_CASE(ssh_receive_file_from_a_test_server) {
    logw::SshSettings settings{};
    if (!test_server(settings) || !logw::ssh_supported()) {
        return;  // No server to copy from.
    }
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string remote{directory.entry("server.bin")};
    const std::vector<std::uint8_t> bytes{pattern((2U * logw::kScpChunkBytes) + 77U)};
    REQUIRE(write_bytes(remote, bytes));

    // The whole file, replacing what was there; no .part file left.
    const std::string local{directory.entry("local.bin")};
    REQUIRE(write_bytes(local, std::vector<std::uint8_t>(10U, 0xEEU)));
    logw::SshSession session{};
    logw::FileTransfer progress{};
    std::string error{};
    CHECK(fetch(session, settings, remote, local, progress, error) == takt::Status::kOk);
    CHECK(error.empty());
    CHECK(progress.total.load() == bytes.size());
    CHECK(progress.copied.load() == bytes.size());
    CHECK(read_bytes(local, bytes.size()) == bytes);
    CHECK(!exists(local + ".part"));

    // A file the server does not have: refused in its words, and nothing saved.
    const std::string missing{directory.entry("missing.bin")};
    CHECK(fetch(session, settings, directory.entry("nothing.bin"), missing, progress, error) != takt::Status::kOk);
    CHECK(!error.empty());
    CHECK(!exists(missing));
    CHECK(!exists(missing + ".part"));

    // A local folder that does not exist: the local error, nothing left behind.
    CHECK(fetch(session, settings, remote, directory.entry("no-folder") + "/local.bin", progress, error) ==
          takt::Status::kNotFound);

    // A file above the limit: refused before any of it comes, and nothing saved.
    logw::HostKey key{};
    REQUIRE(session.connect(settings, key) == takt::Status::kOk);
    const std::string small{directory.entry("small.bin")};
    CHECK(session.receive_file(settings, false, remote, small, bytes.size() - 1U, progress, error) ==
          takt::Status::kResourceLimit);
    CHECK(progress.total.load() == bytes.size());
    CHECK(progress.copied.load() == 0U);
    CHECK(!exists(small));
    CHECK(!exists(small + ".part"));
    // At the limit: copied.
    REQUIRE(session.connect(settings, key) == takt::Status::kOk);
    CHECK(session.receive_file(settings, false, remote, small, bytes.size(), progress, error) == takt::Status::kOk);
    CHECK(read_bytes(small, bytes.size()) == bytes);
}

TEST_CASE(ssh_list_folder_of_a_test_server) {
    logw::SshSettings settings{};
    if (!test_server(settings) || !logw::ssh_supported()) {
        return;  // No server to list.
    }
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    REQUIRE(write_bytes(directory.entry("file.txt"), pattern(10U)));
    REQUIRE(takt::is_ok(takt::create_directory(directory.entry("sub").c_str(), 0x1EDU)));

    logw::SshSession session{};
    logw::HostKey key{};
    REQUIRE(session.connect(settings, key) == takt::Status::kOk);
    REQUIRE(session.open_sftp(settings, false) == takt::Status::kOk);
    // The folder made here (the server shares this machine's files): the folder first, then the file.
    logw::RemoteFolder folder{};
    CHECK(session.list_folder(directory.entry(""), folder) == takt::Status::kOk);
    REQUIRE(folder.entries.size() == 2U);
    CHECK(folder.entries[0U].name == "sub");
    CHECK(folder.entries[0U].folder);
    CHECK(folder.entries[1U].name == "file.txt");
    CHECK(!folder.entries[1U].folder);
    CHECK(folder.entries[1U].size == 10U);
    CHECK(folder.entries[1U].modified > 0);
    CHECK(!folder.more);
    // The home folder, on the same connection: a full path.
    CHECK(session.list_folder("", folder) == takt::Status::kOk);
    CHECK(!folder.path.empty());
    CHECK(folder.path[0U] == '/');
    // A folder that is not there, and a file: refused, and the connection still works.
    CHECK(session.list_folder(directory.entry("missing"), folder) == takt::Status::kNotFound);
    CHECK(session.list_folder(directory.entry("file.txt"), folder) == takt::Status::kInvalidArgument);
    CHECK(session.list_folder("/", folder) == takt::Status::kOk);
    CHECK(folder.path == "/");
    session.close();
    CHECK(session.list_folder("/", folder) == takt::Status::kNotRunning);
}
