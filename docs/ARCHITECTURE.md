# Architecture

logwerk takes records from an application's threads (or lines from another program) and shows them on a screen
split in two: a fixed **header** (a banner, and per level its count and latest record) and the live **logs**
below. This page describes how the pieces fit; each header in `core/include/logw/` holds the exact contract
of its part.

## Data flow and threads

```
 producer threads (any, real-time ones too)          text sources (not real-time)
   g_log.warn("x {}", v)                               tail: lines of a file / pipe
        │  Logger<N>: Record → MpmcQueue                 bridge: takt::Logger lines
        │  (no lock, no heap, no I/O; full → dropped)        │  LineInbox: copy under a mutex
        ▼                                                    ▼  (bounded; full → dropped)
 ┌──────────────────────── the view's thread (one, not real-time) ─────────────────────────┐
 │ drain: Logger::drain() → format_message() ─┐                                             │
 │        LineInbox::drain() ─────────────────┼─▶ LogStore::add() (sanitise, cut, count,   │
 │        WallClock: monotonic → Unix ms      │    latest per level, ring of lines)         │
 │                                            │   LogStore::set_dropped(sum of dropped)     │
 │ keys: Terminal::next_key() → LogBrowser (search, filter, filter out, export, scrolling)   │
 │ on resize, store change or a key (≤ fps):                                                 │
 │   layout(screen, banner) → LogBrowser::compose() (lines, marks, status row)               │
 │   → compose_frame(store, banner, layout) → encode_frame() → write                         │
 └───────────────────────────────────────────────────────────────────────────────────────────┘
                                         ▼
                        Terminal (console/): alternate screen, size, resize events, keys
```

One thread owns everything after the queues — the store, the frame, the terminal — so none of it needs locks.
The producer side keeps taktwerk's real-time rules; the rest is application code (AGENTS.md, "Rules").

## Groups of `logw-core`

| Group | Headers | What |
|---|---|---|
| `app` | `about.hpp` | the version |
| `level` | `level.hpp` | the six levels, their names, `parse_level()` (options), `detect_level()` (lines of other programs) |
| `text` | `sanitize.hpp`, `width.hpp`, `format.hpp` | terminal-safe text; cells of UTF-8 text and cutting with `…`; times of day and counts |
| `log` | `logger.hpp`, `wall_clock.hpp`, `inbox.hpp`, `store.hpp`, `line_format.hpp`, `takt_bridge.hpp` | the producer queue and its drain; monotonic → wall time; the inbox for text lines; the store the views read; other programs' lines read by a format file or guessed; taktwerk's logger into the inbox |
| `view` | `layout.hpp`, `style.hpp`, `banner.hpp`, `frame.hpp` | where things go for a screen size; colours; banners and the size of a picture banner (`fit_picture()`); the cell grid, composing it, encoding it as ANSI |

The `view` group is independent of any terminal: a frame is plain data, so the tests compare frames as text,
and the GUI reuses the store and the layout rules.

## Resizing

Nothing is cached across sizes. On every resize the view calls `layout()` with the new size, resizes its
`Frame`, composes it from the store, and writes it with `clear_screen` set. Because the store keeps the last
`history_lines` lines, a taller screen shows older lines again; a narrower one cuts them with `…`. The layout's
rules (side by side, stacked, banner hidden, level rows given up from TRACE upward, a minimum of log rows) are
in `layout.hpp` with worked examples. A picture banner (`--banner-image`) is the one thing drawn again for each
size: the view's `BannerMaker` asks letterwerk to convert the picture at `fit_picture()`'s size, so it shrinks and
grows with the window and always fits the layout.

## The terminal: `logwerk` (console/)

The terminal backend is platform-specific: POSIX (termios, `SIGWINCH`,
`ioctl(TIOCGWINSZ)`, `poll`) and Windows (virtual-terminal mode, UTF-8 output, console input events and a size
poll, `SetConsoleCtrlHandler`). The view runs the loop above on its own thread; the tool's commands
(`demo`, `tail`) feed it.

- `logw-terminal` (`console/include/logw/terminal/`): `terminal.hpp` (the backend; keys come from
  `/dev/tty` or `CONIN$` when standard input is a pipe, decoded into a `KeyQueue` by `keys.hpp`), `view.hpp` (the
  loop), `browse.hpp` (`LogBrowser`: what the keys do to the logs — the search, the filter, the words filtering
  out, levels hidden, export, scrolling back — kept as two `FilteredLines`, the shown lines and the matches, as the
  GUI's toolbar does; `compose_frame()` draws the lines it gives, marks the search and its status row), `picture.hpp` (picture banners
  through letterwerk; a stand-in when logwerk is built without it, `LOGW_PICTURES`), `tail.hpp` (lines split from
  a stream, read by a `LineFormat`, into a `LineInbox`).
- `tail` reads on its own thread: a file is followed (polled, and read again from the start when truncated);
  standard input is read until it ends. The view drains the inbox each frame.
- letterwerk (`external/letterwerk`, only its core) is optional: without it, `--banner-image` reports that the build
  has no picture banners.

## The window: `logwerk-gui` (gui/)

Dear ImGui over GLFW and OpenGL 3 (`external/imgui`, `external/glfw`), built where their system headers exist
(`LOGW_BUILD_GUI=AUTO`). It reuses everything below the screen: the sources (`logw-terminal`'s `tail.hpp`,
`demo_records.hpp`, `command_options.hpp`), the store, and `view/log_view.hpp`, whose `FilteredLines` keeps the
lines that pass the toolbar's filter up to date by line numbers, examining only new lines each frame. The window
is drawn every frame from the store: the header's banner (text, or the picture as a texture) goes beside the
level rows, above them or nowhere by the same rule as `layout()`, measured in the font's cells; the logs pane
uses `ImGuiListClipper`, so only the visible lines are drawn whatever the history's size.


### Several sources (`gui/src/log_panel.*`)

Each source of logwerk-gui — the start-up source (`demo`, `tail`), every command started from "Run a command" (a
`CommandJob` each, up to `kMaxCommands`), and the debugging run — has its own `LogPanel`: a `LogStore`, the
toolbar's filter and `FilteredLines`, its Export and Autosave. Every frame each source is drained into its own panel
(`LogPanel::drain()`, in rounds no larger than the history) and each round's new lines are copied into the "All"
panel (`copy_new_lines()`, `log/store.hpp`), which the Logs section shows. With two sources or more each also has a
logs window of its own; the Header and the Toolbar draw the panel of the source whose window had the focus last
(`GuiApp::current_`). Everything stays on the window's thread: the panels need no locks.

### Section heights (`GuiApp::fit_sections()`)

The Header, "Run a command" and the Toolbar are as tall as their content. Each measures, before its `End()`, the
height its content needed this frame (`content_height()`), and once every window is drawn `fit_sections()` walks
the dock tree of the main dock space: children first, each node either wants a height (a leaf showing one of these
sections, or a split whose shown children all want one) or fills (the logs, the central node, anything else); then
parents first, a split one above the other gives a wanting child its height through the node's `SizeRef` (read by
Dear ImGui's layout at the next frame's `DockSpaceOverViewport()`) and the other child the rest, and locks the edge
between them (`ImGuiDockNodeFlags_NoResizeY`). A section whose content needs more than its share of the window is
set to that share once and then left to the user, with its scrollbar.
