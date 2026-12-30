#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <string_view>

#include "logw/log/takt_bridge.hpp"
#include "logw/text/sanitize.hpp"
#include "logw/text/width.hpp"
#include "logw/view/banner.hpp"
#include "takt/core/status.hpp"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text{(size > 0U) ? reinterpret_cast<const char*>(data) : "", size};
    std::size_t position{0U};
    while (position < text.size()) {
        const std::size_t before{position};
        static_cast<void>(logw::decode_utf8(text, position));  // only how far it goes matters here
        if ((position <= before) || (position > text.size())) {
            std::abort();
        }
    }
    std::string clean{};
    logw::sanitize(text, clean);
    if (!logw::is_sanitized(clean) || (clean.size() > (3U * text.size()))) {
        std::abort();  // no control character may reach the terminal
    }
    logw::Banner banner{};
    if (takt::is_ok(logw::parse_banner(text, banner)) == banner.empty()) {
        std::abort();
    }
    for (const std::string& line : banner.lines) {
        if (!logw::is_sanitized(line) || (logw::display_width(line) > banner.columns)) {
            std::abort();
        }
    }
    logw::TaktLine parsed{};
    static_cast<void>(logw::parse_takt_line(text, parsed));  // any text may be refused
    return 0;
}
