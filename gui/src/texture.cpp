/// @file texture.cpp
/// @brief A picture on the GPU, for ImGui::Image().

#include "texture.hpp"

#include <GLFW/glfw3.h>  // includes the system's OpenGL header (OpenGL 1.1 is enough for textures)

namespace logw::gui {

Texture::~Texture() noexcept {
    clear();
}

void Texture::upload(const std::vector<std::uint8_t>& rgba, const std::uint32_t width,
                     const std::uint32_t height) noexcept {
    const std::uint64_t expected{static_cast<std::uint64_t>(width) * height * 4U};
    if ((width == 0U) || (height == 0U) || (rgba.size() != expected)) {
        clear();
        return;
    }
    if (name_ == 0U) {
        GLuint name{0U};
        glGenTextures(1, &name);
        name_ = std::uint32_t{name};  // GLuint is a 32-bit unsigned integer on every platform
    }
    glBindTexture(GL_TEXTURE_2D, GLuint{name_});
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    // Rows from the top: ImGui draws texture row 0 at the top.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0U);
    width_ = width;
    height_ = height;
}

void Texture::clear() noexcept {
    if (name_ != 0U) {
        const GLuint name{name_};
        glDeleteTextures(1, &name);
    }
    name_ = 0U;
    width_ = 0U;
    height_ = 0U;
}

}  // namespace logw::gui
