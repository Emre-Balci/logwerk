#include "app/parent_directory.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "takt/file/file.hpp"

namespace logw {
namespace {

#if defined(_WIN32)
constexpr std::string_view kSeparators{"/\\"};
#else
constexpr std::string_view kSeparators{"/"};
#endif

constexpr std::uint32_t kPermissions{0x1FFU};  // Octal 0777, before the umask.

}  // namespace

void create_parent_directories(const std::string_view path) noexcept {
    // Bounded: each round goes on behind the separator that it found.
    std::size_t end{path.find_first_of(kSeparators, 1U)};
    while (end != std::string_view::npos) {
        const std::string directory{path.substr(0U, end)};
        // Most of them exist, and the last error shows when the file is written.
        static_cast<void>(takt::create_directory(directory.c_str(), kPermissions));
        end = path.find_first_of(kSeparators, end + 1U);
    }
}

}  // namespace logw
