// Text banners: see text_banner.hpp. The letterwerk styles are drawn by letterwerk_text_banner(), in picture.cpp (with
// letterwerk) or picture_none.cpp (without it).
#include "logw/terminal/text_banner.hpp"

#include <cstddef>
#include <string>
#include <string_view>

#include "letterwerk_text.hpp"
#include "logw/text/width.hpp"
#include "logw/view/text_banner.hpp"

namespace logw {
namespace {

bool same_ignoring_case(const std::string_view value, const std::string_view word) noexcept {
    bool same{value.size() == word.size()};
    for (std::size_t i{0U}; same && (i < value.size()); ++i) {
        const char character{value[i]};
        const char lower{((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a')
                                                                    : character};
        same = (lower == word[i]);
    }
    return same;
}

}  // namespace

takt::Status parse_banner_font(const std::string_view value, TextBannerSettings& settings) noexcept {
    if (value.empty()) {
        return takt::Status::kInvalidArgument;
    }
    settings.figlet_path.clear();
    if (same_ignoring_case(value, "logwerk")) {
        settings.font = BannerFont::kLogwerk;
    } else if (same_ignoring_case(value, "block")) {
        settings.font = BannerFont::kBlock;
    } else if (same_ignoring_case(value, "big")) {
        settings.font = BannerFont::kBig;
    } else {
        settings.font = BannerFont::kFiglet;
        settings.figlet_path = std::string{value};
    }
    return takt::Status::kOk;
}

bool valid_banner_ink(const std::string_view ink) noexcept {
    if (ink.empty()) {
        return false;
    }
    std::size_t position{0U};
    const char32_t code_point{decode_utf8(ink, position)};
    const bool control{(code_point <= U' ') || (code_point == U'\x7F') ||
                       ((code_point >= U'\x80') && (code_point < U'\xA0'))};
    return (position == ink.size()) && !control && (code_point != U'�');
}

takt::Status make_text_banner(const TextBannerSettings& settings, Banner& banner) noexcept {
    if (settings.font == BannerFont::kLogwerk) {
        return render_text_banner(std::string_view{settings.text}, settings.spacing, banner);
    }
    if ((settings.font == BannerFont::kBig) && !valid_banner_ink(settings.ink)) {
        return takt::Status::kInvalidArgument;
    }
    if (settings.text.empty() || (settings.text.size() > kMaxBannerTextBytes)) {
        return settings.text.empty() ? takt::Status::kInvalidArgument : takt::Status::kResourceLimit;
    }
    // "\n" written as two characters starts a new line, as for logwerk's own font.
    std::string text{};
    for (std::size_t i{0U}; i < settings.text.size(); ++i) {
        if ((settings.text[i] == '\\') && ((i + 1U) < settings.text.size()) && (settings.text[i + 1U] == 'n')) {
            text.push_back('\n');
            ++i;
        } else {
            text.push_back(settings.text[i]);
        }
    }
    return letterwerk_text_banner(settings, text, banner);
}

}  // namespace logw
