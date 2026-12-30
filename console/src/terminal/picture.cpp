// Picture banners through letterwerk's library: see picture.hpp. Built only when LOGW_HAS_PICTURES (the
// top-level CMakeLists.txt); picture_none.cpp stands in for it otherwise.
#include "logw/terminal/picture.hpp"

#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "letter/app/convert.hpp"
#include "letter/output/writers.hpp"
#include "letter/render/canvas.hpp"
#include "letter/text/banner.hpp"
#include "letter/text/figlet.hpp"
#include "letter/version.hpp"
#include "letterwerk_text.hpp"
#include "logw/text/width.hpp"
#include "takt/containers/span.hpp"

namespace logw {

struct PictureBanner::Picture final {
    letter::Image image{};
};

namespace {

std::uint32_t clamp_rows(const std::uint32_t rows) noexcept {
    return (rows < 1U) ? 1U : ((rows > kMaxPictureRows) ? kMaxPictureRows : rows);
}

takt::Status make_from(const void* const context, const Size screen, const std::uint32_t min_log_rows,
                       Banner& banner) noexcept {
    return static_cast<const PictureBanner*>(context)->make(screen, min_log_rows, banner);
}

}  // namespace

bool pictures_supported() noexcept {
    return true;
}

std::string_view pictures_library_version() noexcept {
    return std::string_view{LETTER_VERSION_STRING};
}

PictureBanner::PictureBanner(const std::uint32_t max_rows) noexcept : picture_{}, max_rows_{clamp_rows(max_rows)} {}

PictureBanner::~PictureBanner() = default;

takt::Status PictureBanner::load(const char* const path) noexcept {
    picture_.reset();
    std::unique_ptr<Picture> loaded{new (std::nothrow) Picture{}};
    if (loaded == nullptr) {
        return takt::Status::kResourceLimit;
    }
    const takt::Status status{letter::load_image(path, loaded->image)};
    if (takt::is_ok(status)) {
        picture_ = std::move(loaded);
    }
    return status;
}

Size PictureBanner::image_size() const noexcept {
    return (picture_ == nullptr) ? Size{} : Size{picture_->image.width(), picture_->image.height()};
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
    banner = Banner{};
    if (picture_ == nullptr) {
        return takt::Status::kNotRunning;
    }
    const Size fit{fit_picture_with_text(image_size(), screen, text_.size(), layout_, max_rows_, min_log_rows)};
    Banner drawn{};
    takt::Status status{takt::Status::kOk};
    if ((fit.columns > 0U) && (fit.rows > 0U)) {
        letter::ConvertOptions options{};
        options.columns = fit.columns;
        options.rows = fit.rows;
        options.mode = letter::Mode::kRamp;
        letter::Canvas canvas{};
        status = letter::convert(picture_->image, options, canvas);
        if (takt::is_ok(status)) {
            std::string text{};
            letter::write_text(canvas, letter::TextOptions{letter::ColorMode::kNone, true}, text);
            // A picture that comes out all blank, or larger than a banner may be, is left out.
            static_cast<void>(parse_banner(std::string_view{text}, drawn));
        }
    }
    if (!takt::is_ok(join_banners(drawn, text_, layout_, banner))) {
        banner = text_;
    }
    return status;
}

void PictureBanner::rgba(std::vector<std::uint8_t>& out) const noexcept {
    out.clear();
    if (picture_ != nullptr) {
        const takt::Span<const letter::Rgba> pixels{picture_->image.pixels()};
        out.reserve(pixels.size() * 4U);
        for (const letter::Rgba& pixel : pixels) {
            out.push_back(pixel.r);
            out.push_back(pixel.g);
            out.push_back(pixel.b);
            out.push_back(pixel.a);
        }
    }
}

takt::Status letterwerk_text_banner(const TextBannerSettings& settings, const std::string_view text,
                                    Banner& banner) noexcept {
    letter::Canvas canvas{};
    takt::Status status{takt::Status::kOk};
    if (settings.font == BannerFont::kFiglet) {
        letter::FigletFont font{};
        status = font.load_file(settings.figlet_path.c_str());
        if (takt::is_ok(status)) {
            status = letter::render_figlet(font, text, canvas);
        }
    } else {
        letter::BannerOptions options{};
        options.spacing = settings.spacing;
        options.compact = (settings.font == BannerFont::kBlock);
        std::size_t position{0U};
        options.ink = settings.ink.empty() ? U'#' : decode_utf8(std::string_view{settings.ink}, position);
        status = letter::render_banner(text, options, canvas);
    }
    std::string drawn{};
    if (takt::is_ok(status)) {
        letter::write_text(canvas, letter::TextOptions{letter::ColorMode::kNone, true}, drawn);
        status = parse_banner(std::string_view{drawn}, banner);
    }
    return status;
}

BannerMaker banner_maker(const PictureBanner& picture) noexcept {
    return BannerMaker{&make_from, &picture};
}

}  // namespace logw
