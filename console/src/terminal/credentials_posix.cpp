// The POSIX side of credentials.hpp: the desktop's keyring (the Secret Service: GNOME Keyring, KWallet) through
// `secret-tool` from libsecret-tools. The password goes through a pipe on secret-tool's standard input or output,
// never on a command line. The account is checked by valid_credential_account() before it is put in a command.

#include <pthread.h>
#include <sys/wait.h>

#include <array>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>

#include "logw/terminal/credentials.hpp"

namespace logw {
namespace {

constexpr std::size_t kMaxPasswordBytes{256U};

/// Closes @p pipe and returns the exit status of its command, or -1.
int exit_status_of(FILE* const pipe) noexcept {
    const int status{::pclose(pipe)};
    return ((status != -1) && WIFEXITED(status)) ? WEXITSTATUS(status) : -1;
}

std::string attributes_of(const std::string_view account) noexcept {
    std::string attributes{"service logwerk-ssh account '"};
    attributes.append(account);
    attributes.push_back('\'');
    return attributes;
}

}  // namespace

bool credential_store_available() noexcept {
    // Deviation (MISRA C++:2023 Rule 21.2.3): system() asks the shell whether secret-tool is installed; the
    // command is fixed text.
    const int status{std::system("command -v secret-tool >/dev/null 2>&1")};  // NOLINT(cert-env33-c): fixed text
    return (status != -1) && WIFEXITED(status) && (WEXITSTATUS(status) == 0);
}

takt::Status save_password(const std::string_view account, const std::string_view password) noexcept {
    if (!valid_credential_account(account) || (password.size() > kMaxPasswordBytes) ||
        (password.find('\0') != std::string_view::npos)) {
        return takt::Status::kInvalidArgument;
    }
    std::string command{"secret-tool store --label='logwerk SSH "};
    command.append(account);
    command.append("' ");
    command.append(attributes_of(account));
    command.append(" >/dev/null 2>&1");
    // Deviation (MISRA C++:2023 Rules 21.2.3 and 30.0.1): popen() runs secret-tool; the password is written to its
    // standard input, so it is never on a command line. The command is fixed text and a checked account.
    FILE* const pipe{::popen(command.c_str(), "w")};  // NOLINT(cert-env33-c): see above
    if (pipe == nullptr) {
        return takt::Status::kNotSupported;
    }
    // Unbuffered: the password goes straight to the pipe, never into a stdio buffer that is freed unwiped.
    static_cast<void>(std::setvbuf(pipe, nullptr, _IONBF, 0U));
    // If secret-tool has ended already, the write must fail (EPIPE) rather than end this program with SIGPIPE: the
    // signal is blocked on this thread for the write and the close, and one that came is taken back.
    sigset_t pipe_signal{};
    static_cast<void>(::sigemptyset(&pipe_signal));
    static_cast<void>(::sigaddset(&pipe_signal, SIGPIPE));
    sigset_t previous{};
    sigset_t pending_before{};
    static_cast<void>(::sigpending(&pending_before));
    const bool was_pending{::sigismember(&pending_before, SIGPIPE) == 1};
    static_cast<void>(::pthread_sigmask(SIG_BLOCK, &pipe_signal, &previous));
    const std::size_t written{std::fwrite(password.data(), 1U, password.size(), pipe)};
    const int status{exit_status_of(pipe)};
    sigset_t pending{};
    static_cast<void>(::sigpending(&pending));
    if (!was_pending && (::sigismember(&pending, SIGPIPE) == 1)) {
        const timespec now{};
        static_cast<void>(::sigtimedwait(&pipe_signal, nullptr, &now));  // Takes the SIGPIPE the write raised.
    }
    static_cast<void>(::pthread_sigmask(SIG_SETMASK, &previous, nullptr));
    if (status == 127) {
        return takt::Status::kNotSupported;
    }
    return ((written == password.size()) && (status == 0)) ? takt::Status::kOk : takt::Status::kSystemError;
}

takt::Status load_password(const std::string_view account, std::string& password) noexcept {
    wipe(password);
    if (!valid_credential_account(account)) {
        return takt::Status::kInvalidArgument;
    }
    const std::string command{"secret-tool lookup " + attributes_of(account) + " 2>/dev/null"};
    FILE* const pipe{::popen(command.c_str(), "r")};  // NOLINT(cert-env33-c): see save_password()
    if (pipe == nullptr) {
        return takt::Status::kNotSupported;
    }
    // Unbuffered: the password is read straight into the buffer below, which is wiped, not into stdio's.
    static_cast<void>(std::setvbuf(pipe, nullptr, _IONBF, 0U));
    std::array<char, kMaxPasswordBytes + 2U> buffer{};
    const std::size_t count{std::fread(buffer.data(), 1U, buffer.size(), pipe)};
    // Whatever is left (an over-long secret) is read and dropped, so that secret-tool can end.
    std::array<char, 64U> rest{};
    bool too_long{count > kMaxPasswordBytes};
    for (std::uint32_t round{0U}; (round < 64U) && (std::fread(rest.data(), 1U, rest.size(), pipe) > 0U); ++round) {
        too_long = true;
    }
    const int status{exit_status_of(pipe)};
    takt::Status result{takt::Status::kOk};
    if (status == 127) {
        result = takt::Status::kNotSupported;
    } else if ((status != 0) || (count == 0U)) {
        result = takt::Status::kNotFound;  // secret-tool lookup exits with 1 when nothing is filed.
    } else if (too_long) {
        result = takt::Status::kSystemError;
    } else {
        password.reserve(kMaxPasswordBytes);
        password.assign(buffer.data(), count);
    }
    volatile char* const bytes{buffer.data()};
    for (std::size_t i{0U}; i < buffer.size(); ++i) {
        bytes[i] = '\0';
    }
    return result;
}

takt::Status forget_password(const std::string_view account) noexcept {
    if (!valid_credential_account(account)) {
        return takt::Status::kInvalidArgument;
    }
    const std::string command{"secret-tool clear " + attributes_of(account) + " >/dev/null 2>&1"};
    FILE* const pipe{::popen(command.c_str(), "r")};  // NOLINT(cert-env33-c): see save_password()
    if (pipe == nullptr) {
        return takt::Status::kNotSupported;
    }
    const int status{exit_status_of(pipe)};
    // secret-tool clear exits with 0 whether or not something was filed.
    return (status == 127) ? takt::Status::kNotSupported
                           : ((status == 0) ? takt::Status::kOk : takt::Status::kSystemError);
}

}  // namespace logw
