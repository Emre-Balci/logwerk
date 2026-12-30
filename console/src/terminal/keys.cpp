#include "logw/terminal/keys.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "logw/text/width.hpp"

namespace logw {
namespace {

constexpr char kEscapeByte{'\x1b'};
constexpr std::size_t kMaxSequenceBytes{16U};
constexpr char32_t kReplacement{0xFFFDU};

/// The key of a control sequence's final byte @p final and first parameter @p parameter (0 when none); kText
/// (meaning none) for one without a meaning here.
KeyCode sequence_key(const char final, const std::uint32_t parameter) noexcept {
    KeyCode code{KeyCode::kText};
    switch (final) {
        case 'A':
            code = KeyCode::kUp;
            break;
        case 'B':
            code = KeyCode::kDown;
            break;
        case 'C':
            code = KeyCode::kRight;
            break;
        case 'D':
            code = KeyCode::kLeft;
            break;
        case 'H':
            code = KeyCode::kHome;
            break;
        case 'F':
            code = KeyCode::kEnd;
            break;
        case 'Z':
            code = KeyCode::kBackTab;
            break;
        case '~':
            if ((parameter == 1U) || (parameter == 7U)) {
                code = KeyCode::kHome;
            } else if ((parameter == 4U) || (parameter == 8U)) {
                code = KeyCode::kEnd;
            } else if (parameter == 3U) {
                code = KeyCode::kDelete;
            } else if (parameter == 5U) {
                code = KeyCode::kPageUp;
            } else if (parameter == 6U) {
                code = KeyCode::kPageDown;
            } else {
                // Function keys and others: no meaning here.
            }
            break;
        default:
            break;
    }
    return code;
}

/// Reads the control sequence that starts at @p position (just after ESC and '[' or 'O'); pushes its key.
/// @return the position after it (the end of @p bytes when it is cut short or too long).
std::size_t read_sequence(const std::string_view bytes, std::size_t position, KeyQueue& queue) noexcept {
    std::uint32_t parameter{0U};
    bool first{true};
    const std::size_t limit{position + kMaxSequenceBytes};
    while ((position < bytes.size()) && (position < limit)) {
        const char byte{bytes[position]};
        ++position;
        if ((byte >= '0') && (byte <= '9')) {
            if (first && (parameter < 1000U)) {
                parameter = (parameter * 10U) + static_cast<std::uint32_t>(byte - '0');
            }
        } else if (byte == ';') {
            first = false;
        } else if ((byte >= '\x40') && (byte <= '\x7e')) {
            const KeyCode code{sequence_key(byte, parameter)};
            if (code != KeyCode::kText) {
                static_cast<void>(queue.push(make_key(code)));
            }
            return position;
        } else {
            // Other intermediate bytes: skipped.
        }
    }
    return bytes.size();
}

/// The key of a control byte (below 0x20, or 0x7F); kText (meaning none) for one without a meaning here.
KeyCode control_key(const char byte) noexcept {
    KeyCode code{KeyCode::kText};
    switch (byte) {
        case '\r':
        case '\n':
            code = KeyCode::kEnter;
            break;
        case '\x7f':
        case '\b':
            code = KeyCode::kBackspace;
            break;
        case '\t':
            code = KeyCode::kTab;
            break;
        case '\x03':
            code = KeyCode::kInterrupt;
            break;
        case '\x15':
            code = KeyCode::kClearLine;
            break;
        default:
            break;
    }
    return code;
}

}  // namespace

Key text_key(const char32_t code_point) noexcept {
    Key key{};
    const auto byte = [](const char32_t value) noexcept { return static_cast<char>(static_cast<std::uint8_t>(value)); };
    const bool control{(code_point < 0x20U) || ((code_point >= 0x7FU) && (code_point <= 0x9FU))};
    if (control || ((code_point >= 0xD800U) && (code_point <= 0xDFFFU)) || (code_point > 0x10FFFFU)) {
        return key;
    }
    if (code_point < 0x80U) {
        key.text[0U] = byte(code_point);
        key.length = 1U;
    } else if (code_point < 0x800U) {
        key.text[0U] = byte(0xC0U | (code_point >> 6U));
        key.text[1U] = byte(0x80U | (code_point & 0x3FU));
        key.length = 2U;
    } else if (code_point < 0x10000U) {
        key.text[0U] = byte(0xE0U | (code_point >> 12U));
        key.text[1U] = byte(0x80U | ((code_point >> 6U) & 0x3FU));
        key.text[2U] = byte(0x80U | (code_point & 0x3FU));
        key.length = 3U;
    } else {
        key.text[0U] = byte(0xF0U | (code_point >> 18U));
        key.text[1U] = byte(0x80U | ((code_point >> 12U) & 0x3FU));
        key.text[2U] = byte(0x80U | ((code_point >> 6U) & 0x3FU));
        key.text[3U] = byte(0x80U | (code_point & 0x3FU));
        key.length = 4U;
    }
    return key;
}

bool KeyQueue::push(const Key& key) noexcept {
    if ((key.code == KeyCode::kText) && (key.length == 0U)) {
        return true;
    }
    if (count_ >= kCapacity) {
        return false;
    }
    keys_[(first_ + count_) % kCapacity] = key;
    ++count_;
    return true;
}

bool KeyQueue::pop(Key& key) noexcept {
    if (count_ == 0U) {
        return false;
    }
    key = keys_[first_];
    first_ = (first_ + 1U) % kCapacity;
    --count_;
    return true;
}

void decode_terminal_input(const std::string_view bytes, KeyQueue& queue) noexcept {
    std::size_t position{0U};
    bool after_return{false};
    // Bounded by the size: every round moves position forwards.
    while (position < bytes.size()) {
        const char byte{bytes[position]};
        const bool was_return{after_return};
        after_return = false;
        if (byte == kEscapeByte) {
            const bool introducer{((position + 1U) < bytes.size()) &&
                                  ((bytes[position + 1U] == '[') || (bytes[position + 1U] == 'O'))};
            if (introducer) {
                position = read_sequence(bytes, position + 2U, queue);
            } else {
                static_cast<void>(queue.push(make_key(KeyCode::kEscape)));
                ++position;
            }
        } else if ((static_cast<std::uint8_t>(byte) < 0x20U) || (byte == '\x7f')) {
            after_return = (byte == '\r');
            if ((byte != '\n') || !was_return) {
                const KeyCode code{control_key(byte)};
                if (code != KeyCode::kText) {
                    static_cast<void>(queue.push(make_key(code)));
                }
            }
            ++position;
        } else {
            const std::size_t start{position};
            const char32_t code_point{decode_utf8(bytes, position)};
            const bool invalid{(code_point == kReplacement) &&
                               (bytes.substr(start, position - start) != "\xEF\xBF\xBD")};
            if (!invalid) {
                static_cast<void>(queue.push(text_key(code_point)));
            }
        }
    }
}

}  // namespace logw
