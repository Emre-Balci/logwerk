// Picture banners without letterwerk (LOGW_HAS_PICTURES is off): see picture.hpp.
#include "logw/terminal/picture.hpp"

#include <string_view>
#include <utility>

#include "letterwerk_text.hpp"

namespace logw {

struct PictureBanner::Picture final {};

namespace {

takt::Status make_from(const void* const context, const Size screen, const std::uint32_t min_log_rows,
                       Banner& banner) noexcept {
    return static_cast<const PictureBanner*>(context)->make(screen, min_log_rows, banner);
}

}  // namespace

bool pictures_supported() noexcept {
    return false;
}

std::string_view pictures_library_version() noexcept {
    return std::string_view{};
}

PictureBanner::PictureBanner(const std::uint32_t max_rows) noexcept
    : picture_{}, max_rows_{(max_rows < 1U) ? 1U : ((max_rows > kMaxPictureRows) ? kMaxPictureRows : max_rows)} {}

PictureBanner::~PictureBanner() = default;

takt::Status PictureBanner::load(const char* const path) noexcept {
    static_cast<void>(path);
    return takt::Status::kNotSupported;
}

Size PictureBanner::image_size() const noexcept {
    return Size{};
}

void PictureBanner::set_text(Banner text, const BannerLayout layout) noexcept {
    text_ = std::move(text);
    layout_ = layout;
}

const Banner& PictureBanner::text() const noexcept {
    return text_;
}

BannerLayout PictureBanner::layout() const noexcept {
    return layout_;
}

takt::Status PictureBanner::make(const Size screen, const std::uint32_t min_log_rows, Banner& banner) const noexcept {
    static_cast<void>(screen);
    static_cast<void>(min_log_rows);
    banner = Banner{};
    return (picture_ == nullptr) ? takt::Status::kNotRunning : takt::Status::kOk;
}

void PictureBanner::rgba(std::vector<std::uint8_t>& out) const noexcept {
    out.clear();
}

takt::Status letterwerk_text_banner(const TextBannerSettings& settings, const std::string_view text,
                                    Banner& banner) noexcept {
    static_cast<void>(settings);
    static_cast<void>(text);
    static_cast<void>(banner);
    return takt::Status::kNotSupported;  // The block, big and FIGlet styles need letterwerk.
}

BannerMaker banner_maker(const PictureBanner& picture) noexcept {
    return BannerMaker{&make_from, &picture};
}

}  // namespace logw
