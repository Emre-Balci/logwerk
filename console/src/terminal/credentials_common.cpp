// The parts of credentials.hpp that are the same on every system.
#include <string>
#include <string_view>

#include "logw/terminal/credentials.hpp"

namespace logw {

std::string credential_account(const std::string_view user, const std::string_view host,
                               const std::uint16_t port) noexcept {
    std::string account{user};
    account.push_back('@');
    account.append(host);
    account.push_back(':');
    account.append(std::to_string(port));
    return account;
}

bool valid_credential_account(const std::string_view account) noexcept {
    bool valid{!account.empty() && (account.size() <= 330U)};
    for (const char character : account) {
        const bool letter{((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z'))};
        const bool digit{(character >= '0') && (character <= '9')};
        const bool sign{(character == '.') || (character == '_') || (character == '-') || (character == '@') ||
                        (character == ':') || (character == '[') || (character == ']') || (character == '%')};
        valid = valid && (letter || digit || sign);
    }
    return valid;
}

void wipe(std::string& text) noexcept {
    // Up to the capacity, which never reallocates: the bytes past size() (a shorter value, a moved-from small string)
    // are wiped too.
    text.resize(text.capacity());
    volatile char* const bytes{text.data()};
    for (std::size_t i{0U}; i < text.size(); ++i) {
        bytes[i] = '\0';
    }
    text.clear();
}

}  // namespace logw
