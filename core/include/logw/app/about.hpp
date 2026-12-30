/// @file about.hpp
/// @brief What the library is: its version.

#ifndef LOGW_APP_ABOUT_HPP
#define LOGW_APP_ABOUT_HPP

#include <string_view>

namespace logw {

/// @return the version of the library, "major.minor.patch": the project() version of CMakeLists.txt.
[[nodiscard]] std::string_view version() noexcept;

}  // namespace logw

#endif  // LOGW_APP_ABOUT_HPP
