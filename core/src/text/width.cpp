#include "logw/text/width.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace logw {
namespace {

constexpr char32_t kReplacementCharacter{0xFFFDU};

[[nodiscard]] constexpr bool in_range(const char32_t value, const char32_t first, const char32_t last) noexcept {
    return (value >= first) && (value <= last);
}

[[nodiscard]] constexpr bool is_continuation_byte(const std::uint8_t byte) noexcept {
    return (byte >= 0x80U) && (byte <= 0xBFU);
}

[[nodiscard]] constexpr std::uint8_t byte_at(const std::string_view text, const std::size_t index) noexcept {
    return static_cast<std::uint8_t>(text[index]);
}

struct CodePointRange final {
    char32_t first;
    char32_t last;
};

/// The 0-cell code points: U+0000, combining marks, and the invisible format characters (zero-width spaces and
/// joiners, the bidirectional marks, embeddings, overrides and isolates, the line and paragraph separators, the
/// word joiner and invisible operators, the variation selectors, the byte order mark).
constexpr std::array<CodePointRange, 22U> kZeroWidth{{
    {0x0000U, 0x0000U},   {0x0300U, 0x036FU},   {0x0483U, 0x0489U}, {0x0591U, 0x05BDU}, {0x0610U, 0x061AU},
    {0x061CU, 0x061CU},   {0x064BU, 0x065FU},   {0x0E31U, 0x0E31U}, {0x0E34U, 0x0E3AU}, {0x0E47U, 0x0E4EU},
    {0x1AB0U, 0x1AFFU},   {0x1DC0U, 0x1DFFU},   {0x200BU, 0x200FU}, {0x2028U, 0x202EU}, {0x2060U, 0x206FU},
    {0x20D0U, 0x20FFU},   {0xFE00U, 0xFE0FU},   {0xFE20U, 0xFE2FU}, {0xFEFFU, 0xFEFFU}, {0xE0100U, 0xE01EFU},
    {0xE0001U, 0xE0001U}, {0xE0020U, 0xE007FU},
}};

/// The 2-cell code points: East Asian Wide and Fullwidth (Unicode 15 EastAsianWidth W and F), the emoji among
/// them, with some blocks of emoji taken whole.
constexpr std::array<CodePointRange, 62U> kWide{{
    {0x1100U, 0x115FU},   {0x231AU, 0x231BU},   {0x2329U, 0x232AU},   {0x23E9U, 0x23ECU},   {0x23F0U, 0x23F0U},
    {0x23F3U, 0x23F3U},   {0x25FDU, 0x25FEU},   {0x2614U, 0x2615U},   {0x2648U, 0x2653U},   {0x267FU, 0x267FU},
    {0x2693U, 0x2693U},   {0x26A1U, 0x26A1U},   {0x26AAU, 0x26ABU},   {0x26BDU, 0x26BEU},   {0x26C4U, 0x26C5U},
    {0x26CEU, 0x26CEU},   {0x26D4U, 0x26D4U},   {0x26EAU, 0x26EAU},   {0x26F2U, 0x26F3U},   {0x26F5U, 0x26F5U},
    {0x26FAU, 0x26FAU},   {0x26FDU, 0x26FDU},   {0x2705U, 0x2705U},   {0x270AU, 0x270BU},   {0x2728U, 0x2728U},
    {0x274CU, 0x274CU},   {0x274EU, 0x274EU},   {0x2753U, 0x2755U},   {0x2757U, 0x2757U},   {0x2795U, 0x2797U},
    {0x27B0U, 0x27B0U},   {0x27BFU, 0x27BFU},   {0x2B1BU, 0x2B1CU},   {0x2B50U, 0x2B50U},   {0x2B55U, 0x2B55U},
    {0x2E80U, 0x303EU},   {0x3041U, 0x33FFU},   {0x3400U, 0x4DBFU},   {0x4E00U, 0x9FFFU},   {0xA000U, 0xA4CFU},
    {0xAC00U, 0xD7A3U},   {0xF900U, 0xFAFFU},   {0xFE30U, 0xFE4FU},   {0xFF00U, 0xFF60U},   {0xFFE0U, 0xFFE6U},
    {0x1F004U, 0x1F004U}, {0x1F0CFU, 0x1F0CFU}, {0x1F18EU, 0x1F18EU}, {0x1F191U, 0x1F19AU}, {0x1F200U, 0x1F202U},
    {0x1F210U, 0x1F23BU}, {0x1F240U, 0x1F248U}, {0x1F250U, 0x1F251U}, {0x1F260U, 0x1F265U}, {0x1F300U, 0x1F64FU},
    {0x1F680U, 0x1F6FFU}, {0x1F7E0U, 0x1F7EBU}, {0x1F7F0U, 0x1F7F0U}, {0x1F900U, 0x1F9FFU}, {0x1FA70U, 0x1FAFFU},
    {0x20000U, 0x2FFFDU}, {0x30000U, 0x3FFFDU},
}};
// The last entries: a count above larger than the ranges listed (zero-filled entries) fails to compile.
static_assert((kZeroWidth.back().first == 0xE0020U) && (kWide.back().first == 0x30000U), "a table lost a range");

template <std::size_t N>
[[nodiscard]] constexpr bool in_table(const std::array<CodePointRange, N>& table, const char32_t value) noexcept {
    bool found{false};
    for (const CodePointRange& range : table) {
        found = found || in_range(value, range.first, range.last);
    }
    return found;
}

}  // namespace

char32_t decode_utf8(const std::string_view text, std::size_t& position) noexcept {
    if (position >= text.size()) {
        return kReplacementCharacter;
    }

    const std::uint8_t first{byte_at(text, position)};
    const std::size_t remaining{text.size() - position};

    if (first <= 0x7FU) {
        ++position;
        return static_cast<char32_t>(first);
    }

    if ((first >= 0xC2U) && (first <= 0xDFU) && (remaining >= 2U)) {
        const std::uint8_t second{byte_at(text, position + 1U)};
        if (is_continuation_byte(second)) {
            const std::uint32_t code_point{((first & 0x1FU) << 6U) | (second & 0x3FU)};
            position += 2U;
            return static_cast<char32_t>(code_point);
        }
    }

    if ((first >= 0xE0U) && (first <= 0xEFU) && (remaining >= 3U)) {
        const std::uint8_t second{byte_at(text, position + 1U)};
        const std::uint8_t third{byte_at(text, position + 2U)};
        const bool second_ok{(first == 0xE0U) ? ((second >= 0xA0U) && (second <= 0xBFU))
                                              : ((first == 0xEDU) ? ((second >= 0x80U) && (second <= 0x9FU))
                                                                  : is_continuation_byte(second))};
        if (second_ok && is_continuation_byte(third)) {
            const std::uint32_t code_point{((first & 0x0FU) << 12U) | ((second & 0x3FU) << 6U) | (third & 0x3FU)};
            position += 3U;
            return static_cast<char32_t>(code_point);
        }
    }

    if ((first >= 0xF0U) && (first <= 0xF4U) && (remaining >= 4U)) {
        const std::uint8_t second{byte_at(text, position + 1U)};
        const std::uint8_t third{byte_at(text, position + 2U)};
        const std::uint8_t fourth{byte_at(text, position + 3U)};
        const bool second_ok{(first == 0xF0U) ? ((second >= 0x90U) && (second <= 0xBFU))
                                              : ((first == 0xF4U) ? ((second >= 0x80U) && (second <= 0x8FU))
                                                                  : is_continuation_byte(second))};
        if (second_ok && is_continuation_byte(third) && is_continuation_byte(fourth)) {
            const std::uint32_t code_point{((first & 0x07U) << 18U) | ((second & 0x3FU) << 12U) |
                                           ((third & 0x3FU) << 6U) | (fourth & 0x3FU)};
            position += 4U;
            return static_cast<char32_t>(code_point);
        }
    }

    ++position;
    return kReplacementCharacter;
}

std::uint32_t cell_width(const char32_t code_point) noexcept {
    // The zero-width ranges are checked first, as the header says.
    if (in_table(kZeroWidth, code_point)) {
        return 0U;
    }
    if (in_table(kWide, code_point)) {
        return 2U;
    }

    return 1U;
}

std::size_t display_width(const std::string_view text) noexcept {
    std::size_t width{0U};
    std::size_t position{0U};
    while (position < text.size()) {
        width += cell_width(decode_utf8(text, position));
    }
    return width;
}

std::size_t fit(const std::string_view text, const std::size_t width, std::string& out) noexcept {
    const std::size_t text_width{display_width(text)};
    if (text_width <= width) {
        out.append(text);
        return text_width;
    }

    if (width == 0U) {
        return 0U;
    }

    const std::size_t length{prefix_bytes(text, width - 1U)};
    const std::string_view prefix{text.substr(0U, length)};
    out.append(prefix);
    out.append(kEllipsis);
    return display_width(prefix) + 1U;
}

std::size_t prefix_bytes(const std::string_view text, const std::size_t width) noexcept {
    std::size_t position{0U};
    std::size_t used{0U};
    while (position < text.size()) {
        std::size_t next{position};
        const std::uint32_t cells{cell_width(decode_utf8(text, next))};
        if ((used + cells) > width) {
            break;
        }
        used += cells;
        position = next;
    }
    return position;
}

std::size_t utf8_prefix_bytes(const std::string_view text, const std::size_t max_bytes) noexcept {
    std::size_t position{0U};
    std::size_t prefix{0U};
    while (position < text.size()) {
        std::size_t next{position};
        // Only how far it goes matters here, not the character.
        static_cast<void>(decode_utf8(text, next));
        if (next > max_bytes) {
            break;
        }
        prefix = next;
        position = next;
    }
    return prefix;
}

}  // namespace logw
