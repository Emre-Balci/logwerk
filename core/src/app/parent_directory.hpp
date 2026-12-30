/// @file parent_directory.hpp
/// @brief Inside logw-core: makes the directory of a file that is about to be written.

#ifndef LOGW_SRC_APP_PARENT_DIRECTORY_HPP
#define LOGW_SRC_APP_PARENT_DIRECTORY_HPP

#include <string_view>

namespace logw {

/// Creates each missing directory of the file @p path, from the first to the last. An error is not reported: writing
/// the file then fails and says why. Separators are '/' and, on Windows, '\\' too.
void create_parent_directories(std::string_view path) noexcept;

}  // namespace logw

#endif  // LOGW_SRC_APP_PARENT_DIRECTORY_HPP
