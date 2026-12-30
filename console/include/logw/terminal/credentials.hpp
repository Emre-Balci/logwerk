/// @file credentials.hpp
/// @brief Remembered SSH passwords, kept by the operating system's own credential store — never in a file of
///        logwerk's: Windows' Credential Manager (encrypted for the user's account), or on Linux the desktop's
///        keyring (GNOME Keyring, KWallet) through `secret-tool` (package libsecret-tools). Where neither is
///        available nothing is remembered.
///
/// A password is filed under its account "user@host:port". The platform code is in credentials_win32.cpp and
/// credentials_posix.cpp. Consumer side; it may block briefly (the keyring may ask to be unlocked).

#ifndef LOGW_TERMINAL_CREDENTIALS_HPP
#define LOGW_TERMINAL_CREDENTIALS_HPP

#include <cstdint>
#include <string>
#include <string_view>

#include "takt/core/status.hpp"

namespace logw {

/// The account a password is filed under: "user@host:port".
[[nodiscard]] std::string credential_account(std::string_view user, std::string_view host, std::uint16_t port) noexcept;

/// Whether an account name can be stored: 1 … 330 bytes of ASCII letters, digits and ". _ - @ : [ ] %" only (the
/// Linux side passes it to secret-tool; host names, IPv4 and bracketed IPv6 addresses and user names fit).
[[nodiscard]] bool valid_credential_account(std::string_view account) noexcept;

/// Whether this machine can remember passwords: always on Windows; on Linux when `secret-tool` is installed.
[[nodiscard]] bool credential_store_available() noexcept;

/// Files @p password under @p account, replacing a password filed there before.
/// @return kOk; kInvalidArgument for an account valid_credential_account() refuses or a password with a NUL or
///         longer than 256 bytes; kNotSupported without a credential store; kSystemError if the store refused.
[[nodiscard]] takt::Status save_password(std::string_view account, std::string_view password) noexcept;

/// Reads the password filed under @p account into @p password (the caller wipes it after use).
/// @return kOk; kNotFound if none is filed; kInvalidArgument; kNotSupported; kSystemError.
[[nodiscard]] takt::Status load_password(std::string_view account, std::string& password) noexcept;

/// Removes the password filed under @p account.
/// @return kOk (also when none was filed); kInvalidArgument; kNotSupported; kSystemError.
[[nodiscard]] takt::Status forget_password(std::string_view account) noexcept;

/// Overwrites every byte @p text holds — its whole capacity, so also bytes an earlier, longer value or a move from
/// it left there — with zeros, then empties it.
void wipe(std::string& text) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_CREDENTIALS_HPP
