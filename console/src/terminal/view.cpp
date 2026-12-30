#include "logw/terminal/view.hpp"

#include <chrono>
#include <string>
#include <string_view>
#include <utility>

#include "logw/text/sanitize.hpp"

namespace logw {
namespace {

struct InboxTarget final {
    LogStore* store;
};

void add_line(const InboxLine& line, void* const context) noexcept {
    static_cast<const InboxTarget*>(context)->store->add(line.level, line.unix_ms, line.text, line.columns);
}

std::size_t drain_inbox(void* const context, LogStore& store, const WallClock& clock, const std::size_t max) noexcept {
    static_cast<void>(clock);  // Inbox lines carry their own Unix times.
    InboxTarget target{&store};
    return static_cast<LineInbox*>(context)->drain(&add_line, &target, max);
}

std::uint64_t inbox_dropped(const void* const context) noexcept {
    return static_cast<const LineInbox*>(context)->dropped();
}

/// Gives @p browser the keys @p terminal has read, against the lines of @p store as they are now (an update()
/// first). Bounded by the key queue's capacity.
/// @return whether there was a key; @p quit is set when one quits.
bool give_keys(Terminal& terminal, LogBrowser& browser, const LogStore& store, const std::int32_t utc_offset_minutes,
               bool& quit) noexcept {
    browser.update(store);
    bool keys{false};
    Key key{};
    while (!quit && terminal.next_key(key)) {
        browser.handle_key(key, store, utc_offset_minutes, quit);
        keys = true;
    }
    return keys;
}

}  // namespace

ViewSource view_source(LineInbox& inbox) noexcept {
    return ViewSource{&drain_inbox, &inbox_dropped, &inbox};
}

std::size_t drain_sources(const takt::Span<const ViewSource> sources, LogStore& store, const WallClock& clock,
                          const std::size_t max_per_source) noexcept {
    std::size_t drained{0U};
    std::uint64_t dropped{0U};
    for (const ViewSource& source : sources) {
        if (source.drain != nullptr) {
            drained += source.drain(source.context, store, clock, max_per_source);
        }
        if (source.dropped != nullptr) {
            const std::uint64_t more{source.dropped(source.context)};
            dropped = (dropped > (UINT64_MAX - more)) ? UINT64_MAX : (dropped + more);
        }
    }
    store.set_dropped(dropped);
    return drained;
}

std::size_t drain_and_save(const takt::Span<const ViewSource> sources, LogStore& store, const WallClock& clock,
                           const std::size_t max_per_source, AutoSave& autosave, const std::int32_t utc_offset_minutes,
                           takt::Status& saved) noexcept {
    saved = takt::Status::kOk;
    if (!autosave.active()) {
        return drain_sources(sources, store, clock, max_per_source);
    }
    const std::size_t source_count{sources.empty() ? 1U : sources.size()};
    std::size_t round_size{store.config().history_lines / source_count};
    round_size = (round_size < 1U) ? 1U : ((round_size > max_per_source) ? max_per_source : round_size);
    std::size_t drained{0U};
    std::size_t left{max_per_source};
    bool more{true};
    // Bounded by max_per_source: each round asks for at least one record of each source.
    while (more && (left > 0U)) {
        const std::size_t asked{(round_size < left) ? round_size : left};
        const std::uint64_t total_before{store.total()};
        const std::uint64_t generation_before{store.generation()};
        const std::size_t round{drain_sources(sources, store, clock, asked)};
        drained += round;
        left -= asked;
        const takt::Status status{autosave.add_new_lines(store, total_before, generation_before, utc_offset_minutes)};
        if (!takt::is_ok(status)) {
            saved = status;
        }
        more = (round > 0U);
        if (more && (left > 0U) && !autosave.active()) {
            drained += drain_sources(sources, store, clock, left);  // Stopped by an error: no rounds any more.
            more = false;
        }
    }
    return drained;
}

bool autosave_note(const AutoSave& autosave, std::string& note) noexcept {
    note.clear();
    std::string text{};
    bool error{false};
    if (autosave.active()) {
        text =
            autosave.last_file().empty()
                ? ("autosave: every " + std::to_string(autosave.config().every) + " lines to " + autosave.config().path)
                : ("autosave: " + std::to_string(autosave.saved_lines()) + " lines saved, last file " +
                   autosave.last_file());
    } else if (!takt::is_ok(autosave.error())) {
        text = "autosave stopped (" + std::string{takt::to_string(autosave.error())} + "): " + autosave.error_file();
        error = true;
    } else {
        // Never started, or stopped: nothing to show.
    }
    sanitize(text, note);
    return error;
}

takt::Status render_screen(const LogStore& store, const ViewOptions& options, const Size size,
                           const std::int32_t utc_offset_minutes, const bool clear_screen, Frame& frame,
                           std::string& out, const std::string_view note, const bool note_error) noexcept {
    LayoutInput input{size, options.banner.size(), options.min_log_rows};
    input.level_count = store.levels().size();
    const Layout screen{layout(input)};
    takt::Status status{frame.resize(size)};
    if (takt::is_ok(status)) {
        ComposeOptions compose{};
        compose.utc_offset_minutes = utc_offset_minutes;
        compose.show_time = options.show_time;
        compose.note = note;
        compose.note_error = note_error;
        if (options.browser != nullptr) {
            options.browser->update(store);
            options.browser->compose(store, screen.too_small ? 0U : screen.logs.rows, compose);
        }
        status = compose_frame(store, options.banner, screen, compose, frame);
    }
    if (takt::is_ok(status)) {
        encode_frame(frame, EncodeOptions{options.color, clear_screen}, out);
    }
    return status;
}

takt::Status run_view(Terminal& terminal, const ViewOptions& options, const takt::Span<const ViewSource> sources,
                      const std::atomic<bool>& stop) noexcept {
    if (!terminal.is_open()) {
        return takt::Status::kNotRunning;
    }
    if ((options.fps < kMinFps) || (options.fps > kMaxFps)) {
        return takt::Status::kInvalidArgument;
    }
    LogStore store{};
    takt::Status status{store.init(options.store)};
    LogBrowser own_browser{};
    LogBrowser& browser{(options.browser != nullptr) ? *options.browser : own_browser};
    store.set_levels(options.levels);
    store.set_columns(options.columns);
    const WallClock clock{WallClock::now()};
    const std::chrono::milliseconds frame_time{1000 / static_cast<std::int64_t>(options.fps)};
    Frame frame{};
    std::string out{};
    ViewOptions current{options};  // options, with the banner that banner_maker made for the current size.
    current.browser = &browser;
    std::int32_t offset{local_utc_offset_minutes(unix_now_ms())};
    std::string note{};
    bool clear{true};
    bool drawn{false};
    std::uint64_t drawn_version{0U};
    const bool store_ready{takt::is_ok(status)};
    bool running{store_ready};
    // Not bounded by a count: the loop runs until the user quits or the caller stops it, one frame per round.
    while (running) {
        const TerminalEvent event{terminal.wait(frame_time)};
        if ((event == TerminalEvent::kQuit) || stop.load(std::memory_order_relaxed)) {
            running = false;
        } else {
            if (event == TerminalEvent::kResize) {
                clear = true;
            }
            offset = local_utc_offset_minutes(unix_now_ms());
            bool note_error{false};
            if (options.autosave != nullptr) {
                takt::Status saved{takt::Status::kOk};
                static_cast<void>(
                    drain_and_save(sources, store, clock, kMaxDrainPerFrame, *options.autosave, offset, saved));
                note_error = autosave_note(*options.autosave, note);
            } else {
                static_cast<void>(drain_sources(sources, store, clock, kMaxDrainPerFrame));
            }
            bool quit{false};
            const bool keys{give_keys(terminal, browser, store, offset, quit)};
            running = !quit;
            // The note changes only with the lines saved, so with the store's version.
            if (running && (clear || !drawn || keys || (store.version() != drawn_version))) {
                // A terminal larger than a frame can hold is drawn in its top-left part.
                const Size size{terminal.size()};
                const Size clamped{(size.columns < kMaxFrameColumns) ? size.columns : kMaxFrameColumns,
                                   (size.rows < kMaxFrameRows) ? size.rows : kMaxFrameRows};
                if (clear && (options.banner_maker.make != nullptr)) {
                    Banner made{};
                    if (takt::is_ok(options.banner_maker.make(options.banner_maker.context, clamped,
                                                              options.min_log_rows, made))) {
                        current.banner = std::move(made);
                    }
                }
                status = render_screen(store, current, clamped, offset, clear, frame, out, note, note_error);
                if (takt::is_ok(status) && clear) {
                    // The Windows console shows the cursor again after a resize: hide it with every full redraw.
                    status = terminal.write(std::string_view{"\x1b[?25l"});
                }
                if (takt::is_ok(status)) {
                    status = terminal.write(out);
                }
                running = takt::is_ok(status);
                drawn = true;
                drawn_version = store.version();
                clear = false;
            }
        }
    }
    if (store_ready) {
        static_cast<void>(browser.export_at_exit(store, offset));
    }
    return status;
}

}  // namespace logw
