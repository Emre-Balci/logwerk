#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string_view>

#include "logw/log/line_format.hpp"
#include "takt/core/status.hpp"

namespace {

/// Whether @p part is empty or lies inside @p whole.
bool inside(const std::string_view part, const std::string_view whole) {
    const std::less_equal<const char*> not_after{};
    return part.empty() ||
           (not_after(whole.data(), part.data()) && not_after(part.data() + part.size(), whole.data() + whole.size()));
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text{(size > 0U) ? reinterpret_cast<const char*>(data) : "", size};
    // The first NUL separates the format file from a line to read with it.
    const std::size_t end{text.find('\0')};
    const std::string_view line{(end == std::string_view::npos) ? text : text.substr(end + 1U)};
    logw::LineFormat format{};
    std::size_t error_line{0U};
    static_cast<void>(logw::parse_line_format(text.substr(0U, end), format, error_line));  // else: it stays as it was
    const logw::ReadLine read{logw::read_line(format, line)};
    if (!inside(read.message, line)) {
        std::abort();
    }
    for (const std::string_view column : read.columns) {
        if (!inside(column, line)) {
            std::abort();
        }
    }
    return 0;
}
