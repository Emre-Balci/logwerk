/// @file takt_bridge.hpp
/// @brief Shows the lines of taktwerk's logger (takt::Logger) on logwerk's screen: a takt::LogSink that puts
///        each line into a LineInbox, which the view drains (view_source(LineInbox&)).
///
/// An application that already logs with taktwerk keeps its loggers and only changes the sink of its draining
/// thread:
/// @code
///   logw::LineInbox inbox{};                     // init()ed before use
///   const logw::WallClock clock{logw::WallClock::now()};
///   logw::TaktBridge bridge{&inbox, &clock};
///   g_control_log.drain(&logw::takt_sink, &bridge, 64U);   // instead of takt::write_log_line_to_fd
/// @endcode
/// Consumer side: it runs on taktwerk's draining thread, never on a real-time one (LineInbox locks).

#ifndef LOGW_LOG_TAKT_BRIDGE_HPP
#define LOGW_LOG_TAKT_BRIDGE_HPP

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "logw/level/level.hpp"
#include "logw/log/inbox.hpp"
#include "logw/log/wall_clock.hpp"
#include "takt/time/clock.hpp"

namespace logw {

/// Largest <seconds> parse_takt_line() accepts (about 292 years of uptime; INT64_MAX ns is 9223372036.85 s).
inline constexpr std::int64_t kMaxTaktSeconds{9223372035};

/// A line of taktwerk's logger, split into its parts.
struct TaktLine final {
    takt::TimePoint time;  ///< MonotonicClock time of the record.
    Level level{Level::kInfo};
    std::string_view message;  ///< A part of the text given to parse_takt_line().
};

/// Splits one line written by takt::format_log_record(): "<seconds>.<nanoseconds> <LEVEL> <message>\n".
/// - The '\n' at the end, if any, and then a '\r' at the end, if any, are not part of the line.
/// - <seconds> is 1 to 10 ASCII digits (leading zeros allowed) with a value of at most kMaxTaktSeconds, so
///   that the time fits takt::Duration's nanoseconds; <nanoseconds> is exactly 9 ASCII digits. time is
///   TimePoint{} + std::chrono::seconds{seconds} + std::chrono::nanoseconds{nanoseconds}.
/// - Exactly one space follows each of the first two fields. <LEVEL> is a word that parse_level() accepts
///   (taktwerk writes DEBUG, INFO, WARNING and ERROR); level is its level.
/// - message is the rest of the line (it may be empty: "1.000000000 INFO \n" gives "").
/// @return kOk and @p line set; kInvalidArgument if @p text does not have this form (then @p line is left
///         untouched).
[[nodiscard]] takt::Status parse_takt_line(std::string_view text, TaktLine& line) noexcept;

/// The context of takt_sink().
struct TaktBridge final {
    LineInbox* inbox{nullptr};
    const WallClock* clock{nullptr};  ///< Maps the lines' MonotonicClock times to Unix times.
};

/// A takt::LogSink. @p context points to a TaktBridge. For each line: if parse_takt_line() accepts it,
/// pushes (level, clock->to_unix_ms(time), message) into the inbox; otherwise pushes the whole line (without
/// its '\n' and '\r', as above) with the level detect_level(line, Level::kInfo) and the time unix_now_ms().
/// A line the inbox drops is counted by the inbox (LineInbox::dropped()).
/// @pre context != nullptr, its inbox and clock are not null, and text != nullptr unless length == 0.
void takt_sink(const char* text, std::size_t length, void* context) noexcept;

}  // namespace logw

#endif  // LOGW_LOG_TAKT_BRIDGE_HPP
