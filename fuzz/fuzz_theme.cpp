#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "logw/view/theme.hpp"
#include "takt/core/status.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text{(size > 0U) ? reinterpret_cast<const char*>(data) : "", size};
    logw::Appearance appearance{};
    std::size_t error_line{0U};
    if (takt::is_ok(logw::parse_appearance(text, appearance, error_line))) {
        // A theme that was read is written so that it reads back the same.
        std::string written{};
        logw::format_appearance(appearance, written);
        logw::Appearance again{};
        if (!takt::is_ok(logw::parse_appearance(written, again, error_line))) {
            std::abort();
        }
        std::string written_again{};
        logw::format_appearance(again, written_again);
        if (written != written_again) {
            std::abort();
        }
    }
    return 0;
}
