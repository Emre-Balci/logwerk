// The parts of ssh.hpp that do not need libssh2: the settings, the password, the server's paths, and the reading loop.
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "logw/log/wall_clock.hpp"
#include "logw/terminal/credentials.hpp"
#include "logw/terminal/ssh.hpp"

namespace logw {

void clear_password(SshSettings& settings) noexcept {
    wipe(settings.password);  // Its whole capacity (credentials.hpp).
}

takt::Status check_login(const SshSettings& settings) noexcept {
    const auto has_space = [](const std::string& text) noexcept {
        return text.find_first_of(std::string_view{" \t\r\n\0", 5U}) != std::string::npos;
    };
    const bool host_ok{!settings.host.empty() && (settings.host.size() <= kMaxHostBytes) && !has_space(settings.host)};
    const bool user_ok{!settings.user.empty() && (settings.user.size() <= kMaxUserBytes) && !has_space(settings.user)};
    const bool password_ok{(settings.password.size() <= kMaxPasswordBytes) &&
                           (settings.password.find('\0') == std::string::npos)};
    return (host_ok && (settings.port > 0U) && user_ok && password_ok) ? takt::Status::kOk
                                                                       : takt::Status::kInvalidArgument;
}

takt::Status check_settings(const SshSettings& settings) noexcept {
    const bool command_ok{!settings.command.empty() && (settings.command.size() <= kMaxCommandBytes) &&
                          (settings.command.find_first_of(std::string_view{"\r\n\0", 3U}) == std::string::npos)};
    return command_ok ? check_login(settings) : takt::Status::kInvalidArgument;
}

std::string remote_file_path(const std::string& folder, const std::string& local_path) noexcept {
    const std::size_t separator{local_path.find_last_of("/\\")};
    std::string name{(separator == std::string::npos) ? local_path : local_path.substr(separator + 1U)};
    if (folder.empty()) {
        return name;
    }
    return (folder.back() == '/') ? (folder + name) : (folder + "/" + name);
}

bool valid_remote_path(const std::string& path) noexcept {
    return !path.empty() && (path.size() <= kMaxRemotePathBytes) && (path.back() != '/') &&
           (path.find_first_of(std::string_view{"\r\n\0", 3U}) == std::string::npos);
}

std::string join_remote_path(const std::string& folder, const std::string& name) noexcept {
    if (folder.empty()) {
        return name;
    }
    return (folder.back() == '/') ? (folder + name) : (folder + "/" + name);
}

std::string remote_parent(const std::string& path) noexcept {
    std::size_t end{path.size()};
    // Bounded by the path: the '/' at its end, but not the root's.
    while ((end > 1U) && (path[end - 1U] == '/')) {
        --end;
    }
    const std::string_view trimmed{path.data(), end};
    const std::size_t separator{trimmed.find_last_of('/')};
    if (separator == std::string_view::npos) {
        return std::string{};
    }
    return (separator == 0U) ? std::string{"/"} : std::string{trimmed.substr(0U, separator)};
}

namespace {

char lower_ascii(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
}

/// Whether @p a comes before @p b in a list: their ASCII letters without case, then their bytes.
bool name_before(const std::string& a, const std::string& b) noexcept {
    const std::size_t common_length{std::min(a.size(), b.size())};
    for (std::size_t i{0U}; i < common_length; ++i) {
        const char left{lower_ascii(a[i])};
        const char right{lower_ascii(b[i])};
        if (left != right) {
            return static_cast<unsigned char>(left) < static_cast<unsigned char>(right);
        }
    }
    return (a.size() != b.size()) ? (a.size() < b.size()) : (a < b);
}

}  // namespace

void sort_remote_entries(std::vector<RemoteEntry>& entries) noexcept {
    std::sort(entries.begin(), entries.end(), [](const RemoteEntry& a, const RemoteEntry& b) noexcept {
        return (a.folder != b.folder) ? a.folder : name_before(a.name, b.name);
    });
}

namespace {

/// read_session_lines()' handler: the line, its '\r's at the end taken out, to the caller's handler.
struct LineTarget final {
    LineHandler handler;
    void* context;
};

void trimmed_line(std::string_view line, void* const context) noexcept {
    const LineTarget* const target{static_cast<const LineTarget*>(context)};
    // Through a pseudo-terminal a line written with "\r\n" arrives as "\r\r\n": the splitter takes one '\r', the
    // others go here. Bounded by the line's length.
    while (!line.empty() && (line.back() == '\r')) {
        line.remove_suffix(1U);
    }
    target->handler(line, target->context);
}

}  // namespace

takt::Status read_session_lines(SshSession& session, LineSplitter& splitter, const LineHandler handler,
                                void* const context, const std::atomic<bool>& stop) noexcept {
    LineTarget target{handler, context};
    std::array<char, 16384U> buffer{};
    takt::Status status{takt::Status::kOk};
    bool ended{false};
    bool stopping{false};
    // Not bounded by a count: it runs until the command's output ends, one read (at most 100 ms) per round. After a
    // stop the session ends the command within 2 x kStopGrace, so the loop ends then at the latest.
    while (takt::is_ok(status) && !ended) {
        if (!stopping && stop.load()) {
            session.stop();  // The command is ended on the server first; its last output is still read.
            stopping = true;
        }
        std::size_t count{0U};
        status =
            session.read(takt::Span<char>{buffer.data(), buffer.size()}, count, ended, std::chrono::milliseconds{100});
        if (takt::is_ok(status) && (count > 0U)) {
            splitter.feed(std::string_view{buffer.data(), count}, &trimmed_line, &target);
        }
    }
    if (ended) {
        splitter.finish(&trimmed_line, &target);
    }
    return status;
}

takt::Status read_session(SshSession& session, LineSplitter& splitter, const LineFormat& format, LineInbox& inbox,
                          const std::atomic<bool>& stop) noexcept {
    struct Target final {
        const LineFormat* format;
        LineInbox* inbox;
    };
    Target target{&format, &inbox};
    const LineHandler push{[](const std::string_view line, void* const context) noexcept {
        const Target* const where{static_cast<const Target*>(context)};
        const ReadLine read{read_line(*where->format, line)};
        static_cast<void>(where->inbox->push(read.level, unix_now_ms(), read.message, read.columns));
    }};
    return read_session_lines(session, splitter, push, &target, stop);
}

}  // namespace logw
