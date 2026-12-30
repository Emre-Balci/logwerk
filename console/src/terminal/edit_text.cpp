/// @file edit_text.cpp
/// @brief A file's bytes as text to edit, and back: see edit_text.hpp.

#include "logw/terminal/edit_text.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#include "logw/text/width.hpp"

namespace logw {
namespace {

constexpr std::string_view kByteOrderMark{"\xEF\xBB\xBF"};
constexpr std::string_view kReplacement{"\xEF\xBF\xBD"};  // U+FFFD, what decode_utf8() gives for a bad byte.

/// Whether @p text is UTF-8 without '\0'.
bool is_text(const std::string_view text) noexcept {
    bool valid{true};
    std::size_t position{0U};
    // Bounded by the text: decode_utf8() moves at least one byte.
    while (valid && (position < text.size())) {
        const std::size_t start{position};
        const char32_t code{decode_utf8(text, position)};
        // U+FFFD is also a character of its own: a bad byte only when the text does not hold its three bytes there.
        valid = (code != U'\0') && ((code != U'\xFFFD') || (text.substr(start, kReplacement.size()) == kReplacement));
    }
    return valid;
}

}  // namespace

takt::Status to_edit_text(std::string_view bytes, std::string& text, EditFormat& format) noexcept {
    text.clear();
    format = EditFormat{};
    if (bytes.size() > kMaxEditBytes) {
        return takt::Status::kResourceLimit;
    }
    if (!is_text(bytes)) {
        return takt::Status::kInvalidArgument;
    }
    if (bytes.substr(0U, kByteOrderMark.size()) == kByteOrderMark) {
        format.bom = true;
        bytes.remove_prefix(kByteOrderMark.size());
    }
    std::size_t lines{0U};
    std::size_t crlf{0U};
    for (std::size_t i{0U}; i < bytes.size(); ++i) {
        if (bytes[i] == '\n') {
            ++lines;
            if ((i > 0U) && (bytes[i - 1U] == '\r')) {
                ++crlf;
            }
        }
    }
    format.crlf = (lines > 0U) && (crlf == lines);
    text.reserve(bytes.size());
    for (std::size_t i{0U}; i < bytes.size(); ++i) {
        const bool line_end_cr{format.crlf && (bytes[i] == '\r') && ((i + 1U) < bytes.size()) &&
                               (bytes[i + 1U] == '\n')};
        if (!line_end_cr) {
            text.push_back(bytes[i]);
        }
    }
    return takt::Status::kOk;
}

std::string from_edit_text(const std::string_view text, const EditFormat& format) noexcept {
    std::string bytes{};
    bytes.reserve(text.size() + kByteOrderMark.size() + (format.crlf ? (text.size() / 8U) : 0U));
    if (format.bom) {
        bytes.append(kByteOrderMark);
    }
    for (std::size_t i{0U}; i < text.size(); ++i) {
        if (format.crlf && (text[i] == '\n') && ((i == 0U) || (text[i - 1U] != '\r'))) {
            bytes.push_back('\r');
        }
        bytes.push_back(text[i]);
    }
    return bytes;
}

}  // namespace logw
