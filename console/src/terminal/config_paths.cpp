// The system-dependent parts of gui_config.hpp: where the user's settings live, and whether a file is private.
#if defined(_WIN32)
// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <aclapi.h>
#include <sddl.h>
#include <windows.h>
#else
#include <sys/stat.h>
#endif

#include <array>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "logw/terminal/gui_config.hpp"

namespace logw {
namespace {

std::string environment(const char* const name) noexcept {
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

#if defined(_WIN32)
/// UTF-8 to UTF-16; empty for invalid UTF-8.
std::wstring wide_path(const char* const path) noexcept {
    const int length{::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, nullptr, 0)};
    std::wstring wide{};
    if (length > 1) {
        wide.resize(static_cast<std::size_t>(length));
        if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, wide.data(), length) != length) {
            wide.clear();
        } else {
            wide.resize(static_cast<std::size_t>(length - 1));  // Without the terminator.
        }
    }
    return wide;
}

/// The SID of the user this program runs as (owned by @p buffer). nullptr when it cannot be read.
PSID current_user(std::array<std::uint8_t, 256U>& buffer) noexcept {
    HANDLE token{nullptr};
    if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token) == FALSE) {
        return nullptr;
    }
    DWORD size{0U};
    const bool read{::GetTokenInformation(token, TokenUser, buffer.data(), static_cast<DWORD>(buffer.size()), &size) !=
                    FALSE};
    static_cast<void>(::CloseHandle(token));
    // Deviation (MISRA C++:2023 Rule 8.2.5): the token's information is laid out by the system in the buffer.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return read ? reinterpret_cast<const TOKEN_USER*>(buffer.data())->User.Sid : nullptr;
}

/// Whether @p sid is SYSTEM or the Administrators group: they can read any file anyway.
bool is_system_or_administrators(const PSID sid) noexcept {
    return (::IsWellKnownSid(sid, WinLocalSystemSid) != FALSE) ||
           (::IsWellKnownSid(sid, WinBuiltinAdministratorsSid) != FALSE);
}
#endif

}  // namespace

std::string user_gui_config_path() noexcept {
    std::string path{};
#if defined(_WIN32)
    const std::string app_data{environment("APPDATA")};
    if (!app_data.empty()) {
        path = app_data + "\\logwerk\\logwerk-gui.conf";
    }
#else
    const std::string config_home{environment("XDG_CONFIG_HOME")};
    const std::string home{environment("HOME")};
    if (!config_home.empty()) {
        path = config_home + "/logwerk/logwerk-gui.conf";
    } else if (!home.empty()) {
        path = home + "/.config/logwerk/logwerk-gui.conf";
    } else {
        // Neither: no user settings file.
    }
#endif
    return path;
}

bool private_file(const char* const path) noexcept {
    if (path == nullptr) {
        return false;
    }
#if defined(_WIN32)
    // As OpenSSH for Windows checks a private key: every entry of the file's access list that lets someone read it
    // must be for its owner, this user, SYSTEM or the Administrators; a file without an access list is anyone's.
    const std::wstring wide{wide_path(path)};
    if (wide.empty()) {
        return false;
    }
    PSID owner{nullptr};
    PACL dacl{nullptr};
    PSECURITY_DESCRIPTOR descriptor{nullptr};
    if (::GetNamedSecurityInfoW(wide.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                &owner, nullptr, &dacl, nullptr, &descriptor) != ERROR_SUCCESS) {
        return false;
    }
    std::array<std::uint8_t, 256U> user_buffer{};
    const PSID user{current_user(user_buffer)};
    bool only_owner{dacl != nullptr};
    constexpr ACCESS_MASK kReads{FILE_READ_DATA | GENERIC_READ | GENERIC_ALL | MAXIMUM_ALLOWED};
    // Bounded: an access list has at most 65535 entries.
    for (DWORD i{0U}; only_owner && (i < dacl->AceCount); ++i) {
        void* entry{nullptr};
        if (::GetAce(dacl, i, &entry) == FALSE) {
            only_owner = false;
            break;
        }
        const auto* const header{static_cast<const ACE_HEADER*>(entry)};
        if (header->AceType != ACCESS_ALLOWED_ACE_TYPE) {
            continue;  // Deny entries take rights away; other kinds (objects, callbacks) are not used for files.
        }
        const auto* const allowed{static_cast<const ACCESS_ALLOWED_ACE*>(entry)};
        if ((allowed->Mask & kReads) == 0U) {
            continue;
        }
        // Deviation (MISRA C++:2023 Rule 8.2.5): the SID starts at SidStart, as the system lays the entry out.
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast, cppcoreguidelines-pro-type-const-cast)
        const PSID sid{const_cast<DWORD*>(&allowed->SidStart)};
        const bool trusted{((owner != nullptr) && (::EqualSid(sid, owner) != FALSE)) ||
                           ((user != nullptr) && (::EqualSid(sid, user) != FALSE)) || is_system_or_administrators(sid)};
        only_owner = trusted;
    }
    static_cast<void>(::LocalFree(descriptor));
    return only_owner;
#else
    struct stat info{};
    return (::stat(path, &info) == 0) && ((info.st_mode & static_cast<mode_t>(S_IRWXG | S_IRWXO)) == 0U);
#endif
}

}  // namespace logw
