/// @file picture.hpp
/// @brief Picture banners (`logwerk demo --banner-image=<file>`): a picture drawn as text by letterwerk's
///        library (external/letterwerk), at the size fit_picture() (view/banner.hpp) gives for the screen, and
///        drawn again after every resize; with a text beside, under or over it (set_text()). Built only where
///        letterwerk is checked out (LOGW_PICTURES in the top-level CMakeLists.txt); elsewhere
///        pictures_supported() is false and load() says so.
///
/// @code
///   logw::PictureBanner picture{};
///   if (takt::is_ok(picture.load("logo.png"))) {
///       options.banner_maker = logw::banner_maker(picture);  // view.hpp: run_view() calls it on resizes
///   }
/// @endcode
/// Consumer side (it allocates and converts); not for real-time threads.

#ifndef LOGW_TERMINAL_PICTURE_HPP
#define LOGW_TERMINAL_PICTURE_HPP

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "logw/terminal/view.hpp"
#include "logw/view/banner.hpp"
#include "logw/view/layout.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// true when logwerk was built with letterwerk.
[[nodiscard]] bool pictures_supported() noexcept;

/// letterwerk's version (e.g. "0.1.0"); "" without letterwerk.
[[nodiscard]] std::string_view pictures_library_version() noexcept;

class PictureBanner final {
public:
    /// @param max_rows the most rows the picture takes (`--banner-rows`), clamped to 1 … kMaxPictureRows.
    explicit PictureBanner(std::uint32_t max_rows = kDefaultPictureRows) noexcept;
    ~PictureBanner();
    PictureBanner(const PictureBanner&) = delete;
    PictureBanner(PictureBanner&&) = delete;
    PictureBanner& operator=(const PictureBanner&) = delete;
    PictureBanner& operator=(PictureBanner&&) = delete;

    /// Reads and decodes the picture @p path (UTF-8): PNG, JPEG, GIF (its first frame), BMP, PNM — whatever
    /// letterwerk's load_image() reads, within its size limits.
    /// @return kOk; kNotSupported without letterwerk; load_image()'s errors (kNotFound, kInvalidArgument for a
    ///         file that is not a picture, kResourceLimit, …). On error the previous picture is dropped.
    [[nodiscard]] takt::Status load(const char* path) noexcept;

    /// The picture's size in pixels; {0, 0} before a successful load().
    [[nodiscard]] Size image_size() const noexcept;

    /// A text drawn with the picture (`--banner-image` with `--banner-text` or `--banner`): make() joins it to the
    /// picture, @p layout saying where it goes. An empty @p text (the default): the picture alone.
    void set_text(Banner text, BannerLayout layout) noexcept;

    /// The text of set_text() (empty for none), and where it goes.
    [[nodiscard]] const Banner& text() const noexcept;
    [[nodiscard]] BannerLayout layout() const noexcept;

    /// Draws the picture for a screen of @p screen cells: S = fit_picture_with_text(image_size(), screen,
    /// text().size(), layout(), max_rows(), min_log_rows) (fit_picture() without a text). For S other than {0, 0},
    /// letterwerk's convert() makes S.columns × S.rows cells in its ramp mode with its default options, write_text()
    /// without colour (trailing blanks trimmed) turns them into text, and parse_banner() makes a banner of it (a
    /// picture that comes out all blank gives none). @p banner is then join_banners() of it and text() — the text
    /// alone when the picture has no room — or text() when they cannot be joined.
    /// @return kOk; kNotRunning before a successful load() (@p banner then empty); convert()'s errors (@p banner
    ///         then the text alone).
    [[nodiscard]] takt::Status make(Size screen, std::uint32_t min_log_rows, Banner& banner) const noexcept;

    /// Copies the picture's pixels into @p out as RGBA8 bytes, row by row from the top: image_size().columns ×
    /// image_size().rows × 4 bytes (none before a successful load()). For a GUI that shows the picture itself.
    void rgba(std::vector<std::uint8_t>& out) const noexcept;

    [[nodiscard]] std::uint32_t max_rows() const noexcept {
        return max_rows_;
    }

private:
    struct Picture;
    std::unique_ptr<Picture> picture_;
    std::uint32_t max_rows_{kDefaultPictureRows};
    Banner text_{};
    BannerLayout layout_{BannerLayout::kRight};
};

/// A BannerMaker (view.hpp) that calls @p picture's make(); @p picture must outlive the view.
[[nodiscard]] BannerMaker banner_maker(const PictureBanner& picture) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_PICTURE_HPP
