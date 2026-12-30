/// @file keys.hpp
/// @brief The keys pressed in the terminal, as the view reads them (Terminal::next_key(), terminal.hpp): decoded
///        from the bytes a POSIX terminal sends (decode_terminal_input()) or from the Windows console's key events
///        (terminal_win32.cpp), and queued in a fixed-size KeyQueue.

#ifndef LOGW_TERMINAL_KEYS_HPP
#define LOGW_TERMINAL_KEYS_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace logw {

enum class KeyCode : std::uint8_t {
    kText,  ///< A character: Key::text.
    kEnter,
    kEscape,
    kBackspace,
    kTab,
    kBackTab,  ///< Shift+Tab.
    kUp,
    kDown,
    kLeft,
    kRight,
    kPageUp,
    kPageDown,
    kHome,
    kEnd,
    kDelete,
    kInterrupt,  ///< Ctrl+C.
    kClearLine,  ///< Ctrl+U.
};

/// Bytes of the longest character Key::text holds (one UTF-8 code point).
inline constexpr std::size_t kKeyTextBytes{4U};

struct Key final {
    KeyCode code{KeyCode::kText};
    /// kText: one code point in UTF-8, never a control character (U+0000-U+001F, U+007F-U+009F).
    std::array<char, kKeyTextBytes> text{};
    std::uint8_t length{0U};

    [[nodiscard]] std::string_view chars() const noexcept {
        return std::string_view{text.data(), length};
    }
};

/// A key of @p code (no text).
[[nodiscard]] constexpr Key make_key(const KeyCode code) noexcept {
    Key key{};
    key.code = code;
    return key;
}

/// A kText key of the code point @p code_point (UTF-8 encoded); a kText key with no text (length 0) for a control
/// character, a surrogate or a value above U+10FFFF.
[[nodiscard]] Key text_key(char32_t code_point) noexcept;

/// Keys waiting to be read: at most kCapacity; more are dropped (a person cannot type faster than a frame reads; a
/// paste longer than that loses its end).
class KeyQueue final {
public:
    static constexpr std::size_t kCapacity{256U};

    /// Adds @p key at the end; a kText key without text is ignored.
    /// @return false when the queue was full (the key is dropped).
    bool push(const Key& key) noexcept;

    /// Takes the oldest key into @p key.
    /// @return false when there is none.
    bool pop(Key& key) noexcept;

    [[nodiscard]] std::size_t size() const noexcept {
        return count_;
    }

    void clear() noexcept {
        first_ = 0U;
        count_ = 0U;
    }

private:
    std::array<Key, kCapacity> keys_{};
    std::size_t first_{0U};
    std::size_t count_{0U};
};

/// Decodes @p bytes read from a POSIX terminal (no canonical mode) into @p queue, in order:
/// - ESC followed by '[' or 'O' starts a control sequence: parameters (digits and ';') then a final byte
///   (0x40-0x7E), at most 16 bytes in all. A, B, C, D: Up, Down, Right, Left; H, F: Home, End; Z: BackTab;
///   '~' with the first parameter 1 or 7: Home, 4 or 8: End, 3: Delete, 5: PageUp, 6: PageDown. Others, and a
///   sequence cut by the end of @p bytes, are skipped. ESC followed by anything else, or last, is kEscape.
/// - '\\r' or '\\n' is kEnter ('\\n' right after '\\r' is skipped); 0x7F and 0x08 kBackspace; '\\t' kTab; 0x03
///   kInterrupt; 0x15 kClearLine; other control bytes are skipped.
/// - Any other byte starts a UTF-8 code point (decode_utf8(), text/width.hpp): a kText key; an invalid byte is
///   skipped, and so is a code point of U+0080-U+009F.
/// A sequence is decoded only when all of it is in @p bytes: the POSIX backend reads up to 1024 bytes at once, so
/// that a burst of keys (a held arrow) is not cut inside a sequence, whose ESC would then be taken for Esc.
/// Bounded by the size of @p bytes.
void decode_terminal_input(std::string_view bytes, KeyQueue& queue) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_KEYS_HPP
