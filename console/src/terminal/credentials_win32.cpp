// The Windows side of credentials.hpp: the Credential Manager (CredWriteW, CredReadW, CredDeleteW), a generic
// credential per account, persisted for this user on this machine and encrypted by Windows for the user.

// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// windows.h first: wincred.h needs its types.
#include <wincred.h>

#include <string>
#include <vector>

#include "logw/terminal/credentials.hpp"

namespace logw {
namespace {

constexpr std::size_t kMaxPasswordBytes{256U};

/// The credential's name: "logwerk SSH user@host:port", as UTF-16.
std::wstring target_of(const std::string_view account) noexcept {
    std::wstring target{L"logwerk SSH "};
    // The account is ASCII (valid_credential_account()), so each byte is one UTF-16 unit.
    for (const char character : account) {
        target.push_back(static_cast<wchar_t>(character));
    }
    return target;
}

}  // namespace

bool credential_store_available() noexcept {
    return true;
}

takt::Status save_password(const std::string_view account, const std::string_view password) noexcept {
    if (!valid_credential_account(account) || (password.size() > kMaxPasswordBytes) ||
        (password.find('\0') != std::string_view::npos)) {
        return takt::Status::kInvalidArgument;
    }
    std::wstring target{target_of(account)};
    std::wstring user_name{target_of(account).substr(11U)};  // The account alone, shown in Credential Manager.
    std::vector<BYTE> blob{};
    blob.reserve(password.size());
    for (const char character : password) {
        blob.push_back(static_cast<BYTE>(character));
    }
    CREDENTIALW credential{};
    credential.Type = CRED_TYPE_GENERIC;
    credential.TargetName = target.data();
    credential.UserName = user_name.data();
    credential.CredentialBlobSize = static_cast<DWORD>(blob.size());
    credential.CredentialBlob = blob.empty() ? nullptr : blob.data();
    credential.Persist = CRED_PERSIST_LOCAL_MACHINE;
    const BOOL written{::CredWriteW(&credential, 0U)};
    // The copy of the password is wiped before the vector frees it.
    volatile BYTE* const bytes{blob.data()};
    for (std::size_t i{0U}; i < blob.size(); ++i) {
        bytes[i] = 0U;
    }
    return (written != FALSE) ? takt::Status::kOk : takt::Status::kSystemError;
}

takt::Status load_password(const std::string_view account, std::string& password) noexcept {
    wipe(password);
    if (!valid_credential_account(account)) {
        return takt::Status::kInvalidArgument;
    }
    const std::wstring target{target_of(account)};
    PCREDENTIALW credential{nullptr};
    if (::CredReadW(target.c_str(), CRED_TYPE_GENERIC, 0U, &credential) == FALSE) {
        return (::GetLastError() == ERROR_NOT_FOUND) ? takt::Status::kNotFound : takt::Status::kSystemError;
    }
    takt::Status status{takt::Status::kOk};
    if ((credential->CredentialBlobSize > kMaxPasswordBytes) ||
        ((credential->CredentialBlobSize > 0U) && (credential->CredentialBlob == nullptr))) {
        status = takt::Status::kSystemError;
    } else {
        password.reserve(kMaxPasswordBytes);  // Reserved first: no copy of the password is left by a reallocation.
        for (DWORD i{0U}; i < credential->CredentialBlobSize; ++i) {
            password.push_back(static_cast<char>(credential->CredentialBlob[i]));
        }
    }
    ::CredFree(credential);
    return status;
}

takt::Status forget_password(const std::string_view account) noexcept {
    if (!valid_credential_account(account)) {
        return takt::Status::kInvalidArgument;
    }
    const std::wstring target{target_of(account)};
    if (::CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0U) != FALSE) {
        return takt::Status::kOk;
    }
    return (::GetLastError() == ERROR_NOT_FOUND) ? takt::Status::kOk : takt::Status::kSystemError;
}

}  // namespace logw
