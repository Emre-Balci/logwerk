/// @file letterwerk_text.hpp
/// @brief Inside logw-terminal: the letterwerk styles of text_banner.hpp, defined in picture.cpp (with letterwerk) or
///        picture_none.cpp (without it, where they report kNotSupported).

#ifndef LOGW_TERMINAL_LETTERWERK_TEXT_HPP
#define LOGW_TERMINAL_LETTERWERK_TEXT_HPP

#include <string_view>

#include "logw/terminal/text_banner.hpp"
#include "logw/view/banner.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// Draws @p text (its lines already separated by '\n') in settings.font (kBlock, kBig or kFiglet) into @p banner.
[[nodiscard]] takt::Status letterwerk_text_banner(const TextBannerSettings& settings, std::string_view text,
                                                  Banner& banner) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_LETTERWERK_TEXT_HPP
