#include "logw/text/sanitize.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

namespace logw {
namespace {

constexpr std::uint8_t kEscapeByte{0x1BU};
constexpr std::uint8_t kTabByte{0x09U};
constexpr std::uint8_t kDelByte{0x7FU};
constexpr std::string_view kReplacementCharacter{"\xEF\xBF\xBD"};

[[nodiscard]] constexpr bool is_continuation(const std::uint8_t byte) noexcept {
    return (byte >= 0x80U) && (byte <= 0xBFU);
}

[[nodiscard]] constexpr bool is_valid_second(const std::uint8_t lead, const std::uint8_t second) noexcept {
    bool valid{is_continuation(second)};
    if (lead == 0xE0U) {
        valid = (second >= 0xA0U) && (second <= 0xBFU);
    } else if (lead == 0xEDU) {
        valid = (second >= 0x80U) && (second <= 0x9FU);
    } else if (lead == 0xF0U) {
        valid = (second >= 0x90U) && (second <= 0xBFU);
    } else if (lead == 0xF4U) {
        valid = (second >= 0x80U) && (second <= 0x8FU);
    }
    return valid;
}

/// Decodes one code point at @p position if it is valid UTF-8; @p length is set only on success.
[[nodiscard]] bool decode_utf8(const std::string_view text, const std::size_t position, char32_t& code_point,
                               std::size_t& length) noexcept {
    const auto lead{static_cast<std::uint8_t>(text[position])};
    if (lead < 0x80U) {
        code_point = static_cast<char32_t>(lead);
        length = 1U;
        return true;
    }
    std::size_t expected{0U};
    if ((lead >= 0xC2U) && (lead <= 0xDFU)) {
        expected = 2U;
    } else if ((lead >= 0xE0U) && (lead <= 0xEFU)) {
        expected = 3U;
    } else if ((lead >= 0xF0U) && (lead <= 0xF4U)) {
        expected = 4U;
    } else {
        return false;
    }
    if ((text.size() - position) < expected) {
        return false;
    }
    const auto second{static_cast<std::uint8_t>(text[position + 1U])};
    if (!is_valid_second(lead, second)) {
        return false;
    }
    for (std::size_t i{2U}; i < expected; ++i) {
        if (!is_continuation(static_cast<std::uint8_t>(text[position + i]))) {
            return false;
        }
    }
    char32_t code{static_cast<char32_t>(lead & (0x7FU >> expected))};
    for (std::size_t i{1U}; i < expected; ++i) {
        const auto continuation{static_cast<std::uint8_t>(text[position + i])};
        code = static_cast<char32_t>((code << 6U) | static_cast<char32_t>(continuation & 0x3FU));
    }
    code_point = code;
    length = expected;
    return true;
}

/// Whether @p code_point is an invisible bidirectional control or a line or paragraph separator (rule 6): ALM
/// U+061C, LRM and RLM U+200E–U+200F, LS and PS U+2028–U+2029, the embeddings and overrides U+202A–U+202E, and
/// the isolates U+2066–U+2069.
[[nodiscard]] constexpr bool is_removed_format(const char32_t code_point) noexcept {
    return (code_point == 0x061CU) || ((code_point >= 0x200EU) && (code_point <= 0x200FU)) ||
           ((code_point >= 0x2028U) && (code_point <= 0x202EU)) || ((code_point >= 0x2066U) && (code_point <= 0x2069U));
}

/// Appends @p piece to @p out if @p out stays within @p limit bytes. @return false (nothing appended) otherwise.
[[nodiscard]] bool append_within(const std::string_view piece, const std::size_t limit, std::string& out) noexcept {
    if ((out.size() > limit) || (piece.size() > (limit - out.size()))) {
        return false;
    }
    out.append(piece);
    return true;
}

/// @return the position after the escape sequence that starts at @p position (rule 1, 2 or 3).
[[nodiscard]] std::size_t skip_escape(const std::string_view in, const std::size_t position) noexcept {
    if ((position + 1U) >= in.size()) {
        return position + 1U;
    }
    const char next{in[position + 1U]};
    const std::size_t remaining{in.size() - position};
    const std::size_t limit{remaining > kMaxEscapeLength ? position + kMaxEscapeLength : in.size()};
    if (next == '[') {
        for (std::size_t i{position + 2U}; i < limit; ++i) {
            const auto byte{static_cast<std::uint8_t>(in[i])};
            if ((byte >= 0x40U) && (byte <= 0x7EU)) {
                return i + 1U;
            }
        }
        return position + 2U;
    }
    if (next == ']') {
        for (std::size_t i{position + 2U}; i < limit; ++i) {
            const auto byte{static_cast<std::uint8_t>(in[i])};
            if (byte == 0x07U) {
                return i + 1U;
            }
            if ((byte == kEscapeByte) && ((i + 1U) < limit) && (in[i + 1U] == '\\')) {
                return i + 2U;
            }
        }
        return position + 2U;
    }
    return position + 2U;
}

}  // namespace

void sanitize(const std::string_view in, std::string& out) noexcept {
    sanitize(in, out, std::numeric_limits<std::size_t>::max());
}

void sanitize(const std::string_view in, std::string& out, const std::size_t max_bytes) noexcept {
    constexpr std::size_t kNoLimit{std::numeric_limits<std::size_t>::max()};
    const std::size_t limit{(max_bytes > (kNoLimit - out.size())) ? kNoLimit : (out.size() + max_bytes)};
    std::size_t position{0U};
    // Bounded by in.size(): every round consumes at least one byte.
    while (position < in.size()) {
        const auto byte{static_cast<std::uint8_t>(in[position])};
        if (byte == kEscapeByte) {
            position = skip_escape(in, position);
            continue;
        }
        std::string_view piece{};
        std::size_t consumed{1U};
        if (byte == kTabByte) {
            piece = " ";
        } else if ((byte < 0x20U) || (byte == kDelByte)) {
            piece = "?";
        } else {
            char32_t code_point{};
            std::size_t length{0U};
            if (!decode_utf8(in, position, code_point, length)) {
                piece = kReplacementCharacter;
            } else {
                consumed = length;
                if ((code_point >= 0x80U) && (code_point <= 0x9FU)) {
                    piece = "?";
                } else if (!is_removed_format(code_point)) {
                    piece = in.substr(position, length);
                } else {
                    // Removed: piece stays empty.
                }
            }
        }
        if (!append_within(piece, limit, out)) {
            break;  // The next character does not fit: the output ends at a whole code point.
        }
        position += consumed;
    }
}

bool is_sanitized(const std::string_view text) noexcept {
    std::size_t position{0U};
    while (position < text.size()) {
        const auto byte{static_cast<std::uint8_t>(text[position])};
        if ((byte < 0x20U) || (byte == kDelByte)) {
            return false;
        }
        char32_t code_point{};
        std::size_t length{0U};
        if (!decode_utf8(text, position, code_point, length)) {
            return false;
        }
        if (((code_point >= 0x80U) && (code_point <= 0x9FU)) || is_removed_format(code_point)) {
            return false;
        }
        position += length;
    }
    return true;
}

}  // namespace logw
