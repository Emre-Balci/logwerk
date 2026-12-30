#include <cstdint>
#include <string>

#include "logw/terminal/picture.hpp"
#include "logw/view/banner.hpp"
#include "logw/view/layout.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

/// A 40 × 20 grey picture (PGM, text): a white disc on black.
std::string disc_picture() {
    std::string text{"P2\n40 20\n255\n"};
    for (std::int32_t y{0}; y < 20; ++y) {
        for (std::int32_t x{0}; x < 40; ++x) {
            const std::int32_t dx{x - 20};
            const std::int32_t dy{y - 10};
            text.append((((dx * dx) / 4) + (dy * dy) < 64) ? "255 " : "0 ");
        }
        text.push_back('\n');
    }
    return text;
}

bool write_text_file(const std::string& path, const std::string& text) noexcept {
    const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    return takt::is_ok(takt::write_file(path.c_str(), bytes, 0x1A4U));
}

}  // namespace

TEST_CASE(picture_before_load) {
    const logw::PictureBanner picture{};
    CHECK(picture.image_size().columns == 0U);
    logw::Banner banner{logw::default_banner()};
    CHECK(picture.make(logw::Size{120U, 40U}, 3U, banner) == takt::Status::kNotRunning);
    CHECK(banner.lines.empty());
    CHECK(picture.max_rows() == logw::kDefaultPictureRows);
    CHECK(logw::PictureBanner{0U}.max_rows() == 1U);
    CHECK(logw::PictureBanner{1000U}.max_rows() == logw::kMaxPictureRows);
    // The About window's letterwerk row: its version, or none without letterwerk.
    CHECK(logw::pictures_library_version().empty() == !logw::pictures_supported());
}

TEST_CASE(picture_load_and_make) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("disc.pgm")};
    REQUIRE(write_text_file(path, disc_picture()));
    logw::PictureBanner picture{8U};
    const takt::Status status{picture.load(path.c_str())};
    if (!logw::pictures_supported()) {
        CHECK(status == takt::Status::kNotSupported);
        return;
    }
    REQUIRE(status == takt::Status::kOk);
    CHECK(picture.image_size().columns == 40U);
    CHECK(picture.image_size().rows == 20U);

    // 120 × 40: fit_picture() gives {32, 8}; the disc's blank margins may be trimmed.
    logw::Banner banner{};
    REQUIRE(picture.make(logw::Size{120U, 40U}, 3U, banner) == takt::Status::kOk);
    CHECK(!banner.lines.empty());
    CHECK(banner.size().columns <= 32U);
    CHECK(banner.size().rows <= 8U);
    CHECK(banner.size().rows >= 4U);

    // A smaller screen gives a smaller banner, drawn again from the picture.
    logw::Banner small{};
    REQUIRE(picture.make(logw::Size{60U, 40U}, 3U, small) == takt::Status::kOk);
    CHECK(small.size().columns <= 18U);
    CHECK(small.size().rows <= 5U);

    // No room: no banner.
    logw::Banner none{logw::default_banner()};
    REQUIRE(picture.make(logw::Size{40U, 10U}, 3U, none) == takt::Status::kOk);
    CHECK(none.lines.empty());

    CHECK(picture.load(directory.entry("missing.png").c_str()) == takt::Status::kNotFound);
    CHECK(picture.image_size().columns == 0U);
}

TEST_CASE(picture_with_a_text) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("disc.pgm")};
    REQUIRE(write_text_file(path, disc_picture()));
    logw::PictureBanner picture{8U};
    if (!logw::pictures_supported()) {
        return;
    }
    REQUIRE(picture.load(path.c_str()) == takt::Status::kOk);
    logw::Banner text{};
    REQUIRE(logw::parse_banner("MY SERVICE", text) == takt::Status::kOk);
    picture.set_text(text, logw::BannerLayout::kRight);
    CHECK(picture.layout() == logw::BannerLayout::kRight);
    CHECK(picture.text().lines.size() == 1U);

    // 120 × 40: the picture, 2 columns, then the text on the middle row.
    logw::Banner banner{};
    REQUIRE(picture.make(logw::Size{120U, 40U}, 3U, banner) == takt::Status::kOk);
    REQUIRE(banner.lines.size() >= 4U);
    REQUIRE(banner.lines.size() <= 8U);
    const std::string& middle{banner.lines[(banner.lines.size() - 1U) / 2U]};
    CHECK(middle.find("  MY SERVICE") != std::string::npos);
    CHECK(banner.columns > 12U);

    // Below: the text on the last row.
    picture.set_text(text, logw::BannerLayout::kBelow);
    REQUIRE(picture.make(logw::Size{120U, 40U}, 3U, banner) == takt::Status::kOk);
    REQUIRE(banner.lines.size() >= 2U);
    CHECK(banner.lines.back().find("MY SERVICE") != std::string::npos);
    CHECK(banner.lines.front().find("MY SERVICE") == std::string::npos);

    // No room for the picture: the text alone.
    REQUIRE(picture.make(logw::Size{40U, 11U}, 3U, banner) == takt::Status::kOk);
    CHECK(banner.lines == text.lines);
}
