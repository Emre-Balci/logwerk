/// @file edit_text.hpp
/// @brief A file's bytes as text to edit, and back: what logwerk-gui's "File transfer" > "Edit file" does with the
///        temporary copy of a server's file. Only text is edited (UTF-8 without '\0'), with its lines ending in "\n"
///        while it is edited; the file's own line ends ("\r\n" or "\n") and its byte order mark come back when it is
///        saved, so that an edit changes only what was edited. Consumer side.

#ifndef LOGW_TERMINAL_EDIT_TEXT_HPP
#define LOGW_TERMINAL_EDIT_TEXT_HPP

#include <cstddef>
#include <string>
#include <string_view>

#include "takt/core/status.hpp"

namespace logw {

/// Largest file that is edited, in bytes (also the most the edited text may grow to).
inline constexpr std::size_t kMaxEditBytes{1048576U};

/// What to_edit_text() took out of a file, which from_edit_text() puts back.
struct EditFormat final {
    bool crlf{false};  ///< Each of its lines ended in "\r\n" (and at least one did).
    bool bom{false};   ///< It began with the UTF-8 byte order mark (EF BB BF).
};

/// @p bytes, a file's contents, as text to edit into @p text: without the byte order mark at its start, and with
/// "\r\n" made "\n" when every line ends in "\r\n" (a file whose lines end in both ways is left as it is: its '\r'
/// stay in the text). @p format says what was taken out.
/// @return kOk; kResourceLimit for more than kMaxEditBytes bytes; kInvalidArgument when the bytes are not text:
///         a '\0' byte, or not UTF-8 (shortest form, no surrogates, at most U+10FFFF). On error @p text is empty.
[[nodiscard]] takt::Status to_edit_text(std::string_view bytes, std::string& text, EditFormat& format) noexcept;

/// The edited @p text as the file's contents: each "\n" made "\r\n" again for format.crlf (one that already has its
/// '\r' is left), and the byte order mark in front for format.bom.
[[nodiscard]] std::string from_edit_text(std::string_view text, const EditFormat& format) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_EDIT_TEXT_HPP
