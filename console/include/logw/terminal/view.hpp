/// @file view.hpp
/// @brief The terminal view: drains the sources into a LogStore and redraws the screen when something changed or
///        the terminal was resized. docs/ARCHITECTURE.md shows the loop.
///
/// @code
///   logw::Logger<4096U> g_log{};                 // the application logs here, from any thread
///   ...
///   logw::Terminal terminal{};
///   if (takt::is_ok(terminal.open())) {
///       const std::array<logw::ViewSource, 1U> sources{{logw::view_source(g_log)}};
///       std::atomic<bool> stop{false};
///       static_cast<void>(logw::run_view(terminal, logw::ViewOptions{}, sources, stop));  // until 'q'
///   }
/// @endcode

#ifndef LOGW_TERMINAL_VIEW_HPP
#define LOGW_TERMINAL_VIEW_HPP

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/level/level_set.hpp"
#include "logw/log/autosave.hpp"
#include "logw/log/inbox.hpp"
#include "logw/log/logger.hpp"
#include "logw/log/store.hpp"
#include "logw/log/wall_clock.hpp"
#include "logw/terminal/browse.hpp"
#include "logw/terminal/terminal.hpp"
#include "logw/view/banner.hpp"
#include "logw/view/frame.hpp"
#include "logw/view/layout.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"

namespace logw {

/// Limits of ViewOptions::fps.
inline constexpr std::uint32_t kMinFps{1U};
inline constexpr std::uint32_t kMaxFps{120U};

/// Most records drain_sources() takes from one source per frame, so that a flood cannot stall the screen.
inline constexpr std::size_t kMaxDrainPerFrame{20000U};

/// Makes the banner for a screen: run_view() calls it at the start and after every resize, and draws what it
/// makes instead of ViewOptions::banner (a picture banner, picture.hpp, is drawn again at each size).
struct BannerMaker final {
    /// Sets @p banner for a screen of @p screen cells whose logs keep @p min_log_rows; returns its status (on an
    /// error run_view() keeps the banner it had).
    takt::Status (*make)(const void* context, Size screen, std::uint32_t min_log_rows,
                         Banner& banner) noexcept {nullptr};
    const void* context{nullptr};
};

struct ViewOptions final {
    StoreConfig store{};
    LevelSet levels{builtin_levels()};  ///< The levels in use (level_set.hpp): given to the store, shown in order.
    /// The columns' names (LineFormat::column_names, log/line_format.hpp): given to the store, shown in order
    /// between the level and the message. None by default.
    std::vector<std::string> columns{};
    Banner banner{};             ///< Empty for no banner.
    BannerMaker banner_maker{};  ///< When make is set, it replaces banner (above).
    std::uint32_t min_log_rows{3U};
    std::uint32_t fps{30U};  ///< Most redraws per second (kMinFps … kMaxFps).
    ColorMode color{ColorMode::kAnsi16};
    bool show_time{true};
    /// When set, run_view() saves the lines it drains with it while it is active (drain_and_save()) and shows its
    /// state on the separator (autosave_note()). The caller starts it before run_view() and stops it after.
    AutoSave* autosave{nullptr};
    /// What the keys do to the logs (browse.hpp: search, filter, filter out, export, scrolling): run_view() and
    /// render_screen() use it when set, and the caller configures it before and reads its exit export after; when
    /// not set, run_view() uses one of its own with the default settings.
    LogBrowser* browser{nullptr};
};

/// Something the view drains each frame: a logwerk or a LineInbox (view_source() makes one), or anything else
/// that can fill a LogStore.
struct ViewSource final {
    /// Moves at most @p max records into @p store, their times mapped by @p clock; returns how many.
    std::size_t (*drain)(void* context, LogStore& store, const WallClock& clock, std::size_t max) noexcept {nullptr};
    /// The records this source has lost so far.
    std::uint64_t (*dropped)(const void* context) noexcept {nullptr};
    void* context{nullptr};
};

namespace detail::view {

struct StoreTarget final {
    LogStore* store;
    const WallClock* clock;
};

inline void add_entry(const Entry& entry, void* const context) noexcept {
    const StoreTarget* const target{static_cast<const StoreTarget*>(context)};
    target->store->add(entry.level, target->clock->to_unix_ms(entry.time), entry.message);
}

template <std::size_t Capacity, std::uint32_t MaxAttempts>
std::size_t drain_logger(void* const context, LogStore& store, const WallClock& clock, const std::size_t max) noexcept {
    StoreTarget target{&store, &clock};
    return static_cast<Logger<Capacity, MaxAttempts>*>(context)->drain(&add_entry, &target, max);
}

template <std::size_t Capacity, std::uint32_t MaxAttempts>
std::uint64_t logger_dropped(const void* const context) noexcept {
    return static_cast<const Logger<Capacity, MaxAttempts>*>(context)->dropped();
}

}  // namespace detail::view

/// A source that drains @p logger (which must outlive the view).
template <std::size_t Capacity, std::uint32_t MaxAttempts>
[[nodiscard]] ViewSource view_source(Logger<Capacity, MaxAttempts>& logger) noexcept {
    return ViewSource{&detail::view::drain_logger<Capacity, MaxAttempts>,
                      &detail::view::logger_dropped<Capacity, MaxAttempts>, &logger};
}

/// A source that drains @p inbox (which must outlive the view). Inbox lines carry their own Unix times.
[[nodiscard]] ViewSource view_source(LineInbox& inbox) noexcept;

/// Drains each source (at most @p max_per_source records each) into @p store, then sets the store's dropped
/// count to the sum of the sources' dropped counts. Sources without a drain function are skipped.
/// @return the number of records drained.
std::size_t drain_sources(takt::Span<const ViewSource> sources, LogStore& store, const WallClock& clock,
                          std::size_t max_per_source) noexcept;

/// drain_sources() for a store whose new lines @p autosave saves (AutoSave::add_new_lines()). While @p autosave is
/// active the sources are drained in rounds of at most max(1, history_lines / sources.size()) records each, and
/// each round's lines are saved before the next round, so that no line leaves the history before it is saved; the
/// rounds end when a round drains nothing or each source was asked for @p max_per_source in all. Stopped (also
/// after an error of the saving), it drains the rest as drain_sources() does.
/// @param saved set to the error that stopped the saving (AutoSave::error()), else kOk.
/// @return the number of records drained.
std::size_t drain_and_save(takt::Span<const ViewSource> sources, LogStore& store, const WallClock& clock,
                           std::size_t max_per_source, AutoSave& autosave, std::int32_t utc_offset_minutes,
                           takt::Status& saved) noexcept;

/// Sets @p note (cleared first) to @p autosave's state, sanitised (text/sanitize.hpp), for the separator
/// (ComposeOptions::note): while active "autosave: every <N> lines to <path>" (config()) before the first write,
/// then "autosave: <M> lines saved, last file <file>" (saved_lines(), last_file()); stopped by an error
/// "autosave stopped (<status>): <file>" (takt::to_string(), error_file()); otherwise empty.
/// @return true for the error.
bool autosave_note(const AutoSave& autosave, std::string& note) noexcept;

/// Draws one screen of @p size from @p store: layout() with the options' banner and min_log_rows,
/// Frame::resize(), compose_frame() (with @p note and @p note_error on the separator, ComposeOptions, and, when
/// options.browser is set, its update() and compose() for the lines, the marks and the status row), and
/// encode_frame() into @p out (with @p clear_screen).
/// @return kOk; the errors of Frame::resize() (a size above the frame's limits) and compose_frame().
[[nodiscard]] takt::Status render_screen(const LogStore& store, const ViewOptions& options, Size size,
                                         std::int32_t utc_offset_minutes, bool clear_screen, Frame& frame,
                                         std::string& out, std::string_view note, bool note_error) noexcept;

/// Runs the view on the calling thread until the terminal reports a quit, a key quits (LogBrowser::handle_key(): q
/// with no prompt open, Ctrl+C) or @p stop becomes true: initialises a LogStore with options.store, then repeatedly
/// waits for the terminal (at most one frame time, 1000 / fps ms), drains the sources (drain_and_save() with
/// options.autosave, when set), updates the browser and gives it the keys read (Terminal::next_key()), and redraws
/// when the store changed, a key was read or the size changed (a resize clears the screen first). The time zone's
/// offset is read again every frame. At the end, the browser's export_at_exit() (its status kept in the browser).
/// @pre terminal.is_open()
/// @return kOk when it ended normally; kInvalidArgument for options outside their limits (fps, the store's
///         limits); kNotRunning if the terminal is not open; the terminal's write errors.
[[nodiscard]] takt::Status run_view(Terminal& terminal, const ViewOptions& options,
                                    takt::Span<const ViewSource> sources, const std::atomic<bool>& stop) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_VIEW_HPP
