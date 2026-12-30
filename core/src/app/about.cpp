#include "logw/app/about.hpp"

#include "logw/version.hpp"

namespace logw {

std::string_view version() noexcept {
    return std::string_view{LOGW_VERSION_STRING};
}

}  // namespace logw
