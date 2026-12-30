/// @file texture.hpp
/// @brief A picture on the GPU, for ImGui::Image(): the picture banner shown as itself (as in letterwerk's GUI).

#ifndef LOGW_GUI_TEXTURE_HPP
#define LOGW_GUI_TEXTURE_HPP

#include <cstdint>
#include <vector>

#include "imgui.h"

namespace logw::gui {

/// An OpenGL texture of RGBA8 pixels, smoothly filtered (a picture banner is usually scaled down). Needs a current
/// OpenGL context for its whole life: create and destroy it between the context's creation and destruction.
class Texture final {
public:
    Texture() noexcept = default;
    ~Texture() noexcept;

    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;
    Texture(Texture&&) = delete;
    Texture& operator=(Texture&&) = delete;

    /// Replaces the texture's pixels: @p rgba holds @p width × @p height × 4 bytes, rows from the top. Anything
    /// else (an empty picture, a size that does not match) clears it.
    void upload(const std::vector<std::uint8_t>& rgba, std::uint32_t width, std::uint32_t height) noexcept;

    /// Deletes the texture.
    void clear() noexcept;

    [[nodiscard]] bool empty() const noexcept {
        return name_ == 0U;
    }

    [[nodiscard]] ImTextureID id() const noexcept {
        return static_cast<ImTextureID>(name_);
    }

    [[nodiscard]] std::uint32_t width() const noexcept {
        return width_;
    }

    [[nodiscard]] std::uint32_t height() const noexcept {
        return height_;
    }

private:
    std::uint32_t name_{0U};  ///< the OpenGL texture name; 0 for none
    std::uint32_t width_{0U};
    std::uint32_t height_{0U};
};

}  // namespace logw::gui

#endif  // LOGW_GUI_TEXTURE_HPP
