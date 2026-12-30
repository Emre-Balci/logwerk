/// @file sources.hpp
/// @brief Where logwerk-gui's records come from: `demo` (threads logging into a logwerk, as logwerk's demo)
///        or `tail <file | ->` (another program's lines, as logwerk's tail, read on a thread).

#ifndef LOGW_GUI_SOURCES_HPP
#define LOGW_GUI_SOURCES_HPP

#include <cstddef>
#include <cstdint>
#include <string>

#include "logw/level/level.hpp"
#include "logw/log/line_format.hpp"
#include "logw/terminal/view.hpp"
#include "takt/core/status.hpp"

namespace logw::gui {

struct SourceSettings final {
    bool none{false};                ///< No source at start (commands are run from the window).
    bool tail{false};                ///< false: demo
    std::string path{};              ///< tail: the file, or "-" for standard input
    std::uint32_t threads{3U};       ///< demo: producer threads, 1 … 16
    std::uint32_t rate{20U};         ///< demo: records per second per thread, 1 … 100000
    std::uint32_t enabled{0xFFFFU};  ///< demo: the levels logged (--level), Logger::set_enabled_levels()
    std::size_t custom_levels{0U};   ///< demo: the user's own levels in use (log_demo_record())
    std::size_t max_line{1024U};     ///< tail: longest line kept, in bytes
};

/// Starts the source of @p settings: the demo's threads, or tail's reading thread (a file is followed as it
/// grows; standard input is read until it ends) with @p format (moved into static storage). One source per
/// process.
/// @return kOk; kAlreadyRunning if a source was started; the input's open error (with @p error set to a line
///         for the user).
[[nodiscard]] takt::Status start_source(const SourceSettings& settings, LineFormat&& format,
                                        std::string& error) noexcept;

/// What the view drains: the started source (a ViewSource without functions for none).
[[nodiscard]] ViewSource started_source() noexcept;

/// Stops the source: the demo's threads and a file's reader are joined; a reader blocked on a pipe is left to
/// end with the process (as in logwerk's tail).
void stop_source() noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_SOURCES_HPP
