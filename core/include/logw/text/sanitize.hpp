/// @file sanitize.hpp
/// @brief Makes text safe to put on a terminal: valid UTF-8 without control characters or escape sequences.
///
/// Every text that reaches the screen from outside (a record's message, a followed file's line, a banner file)
/// goes through sanitize() first, so that it cannot move the cursor, change colours, clear the screen, ring
/// the bell, or break the header. Everything after it (cell widths, cutting, the frame) may assume its output.

#ifndef LOGW_TEXT_SANITIZE_HPP
#define LOGW_TEXT_SANITIZE_HPP

#include <cstddef>
#include <string>
#include <string_view>

namespace logw {

/// Most bytes of one escape sequence that sanitize() skips; see rule 2.
inline constexpr std::size_t kMaxEscapeLength{256U};

/// Appends a terminal-safe copy of @p in to @p out (which is not cleared first).
///
/// @p in is read from left to right, once, and each step applies the first rule that matches at the
/// current position:
/// 1. **CSI** — ESC (0x1B) followed by '[': the sequence is removed, up to and including its final byte (the
///    first byte in 0x40–0x7E after the '['). So colour codes from a program's output ("\x1b[31mred\x1b[0m")
///    disappear and their text ("red") stays.
/// 2. **OSC** — ESC followed by ']': removed up to and including the first BEL (0x07), or the first ESC '\\'
///    (both bytes). Rules 1 and 2 remove at most kMaxEscapeLength bytes counted from the ESC: when no end
///    is found within them (or before the end of @p in), only the ESC and the '[' or ']' are removed, and
///    reading goes on after them (the rest is then ordinary text).
/// 3. **Other ESC** — ESC followed by any other byte: both are removed. A lone ESC at the end is removed.
/// 4. **Tab** (0x09) — becomes one space.
/// 5. **Other C0 controls and DEL** (0x00–0x1F except tab and ESC, and 0x7F; also CR and LF) — each becomes '?'.
/// 6. **UTF-8** — a valid UTF-8 sequence (shortest form, no surrogates, at most U+10FFFF) is copied, except
///    that the C1 controls U+0080–U+009F become '?' (one '?' per code point), and that the invisible
///    bidirectional controls and the line and paragraph separators are removed: U+061C, U+200E–U+200F,
///    U+2028–U+2029, U+202A–U+202E, U+2066–U+2069 (so that a line cannot reorder the text drawn after it, as in
///    "Trojan Source", nor break a line where the terminal and the layout disagree).
/// 7. **Invalid UTF-8** — anything else: one byte is consumed and U+FFFD (EF BF BD) is appended. A truncated
///    sequence at the end therefore gives one U+FFFD per remaining byte.
///
/// Example: "a\tb\x1b[1;31mc\x1b[0m\r\n\xff" → "a bc??\xEF\xBF\xBD".
/// The output is never longer than 3 × in.size() bytes; out may be reserved accordingly.
/// The loop is bounded by in.size() (every step consumes at least one byte).
void sanitize(std::string_view in, std::string& out) noexcept;

/// sanitize() that appends at most @p max_bytes bytes: it stops before the first character (one step of the
/// rules above) that would take @p out past them, so the output ends at a whole code point and is exactly the
/// first utf8_prefix_bytes(s, max_bytes) bytes (text/width.hpp) of what sanitize() would append, s. @p in is
/// read no further than that character, and @p out never grows by more than @p max_bytes, whatever the size of
/// @p in.
void sanitize(std::string_view in, std::string& out, std::size_t max_bytes) noexcept;

/// @return true if @p text is what sanitize() leaves unchanged: valid UTF-8 without the bytes and code
///         points that rules 1–6 change. sanitize(text) == text exactly when this is true.
[[nodiscard]] bool is_sanitized(std::string_view text) noexcept;

}  // namespace logw

#endif  // LOGW_TEXT_SANITIZE_HPP
