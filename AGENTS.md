# logwerk — notes for coding agents

These notes are for every agent working on this repository.
`CLAUDE.md` only imports this file, so put shared instructions here, not there.

logwerk is a C++17 logging library with levels, `logw-core`, and two views of its logs, built on the `taktwerk` library,
for Linux and Windows: a terminal program, `logwerk`, and a GUI, `logwerk-gui`. Both have a fixed **header** (a banner, and
the count and the latest record of each level) and the live **logs** below it.

Read [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) first: the threads, the groups and their types.
[docs/GUIDE.md](docs/GUIDE.md) has every option and how to build. Use what taktwerk has (`Status`, `Span`, `StaticString`,
`MpmcQueue`, `LogArgument` and `format_log_record`, `MonotonicClock`, the file functions, the command line) instead of
writing it again; its rules are in `external/taktwerk/AGENTS.md`.

## Layout
- `core/` — `logw-core` (`logw::core`), everything that is not user interface. Headers in `core/include/logw/<group>/`,
  sources in `core/src/<group>/`, tests in `core/tests/<group>/`. A new file is added to `core/CMakeLists.txt`, its test to
  `core/tests/CMakeLists.txt` (and a new group to `LOGW_CORE_TEST_GROUPS`).
- `console/` — `logw-terminal` (`logw::terminal`: the terminal, the view, commands, SSH, gdb, settings; the GUI uses it
  too) and `logwerk`, the program (`console/src/commands.cpp`). Platform code is in `<name>_posix.cpp` and
  `<name>_win32.cpp` next to each other, chosen in `console/CMakeLists.txt`.
- `gui/` — `logwerk-gui`, Dear ImGui over GLFW and OpenGL 3. Built where GLFW's system headers exist (`LOGW_BUILD_GUI`:
  AUTO, but OFF inside a parent project); on Linux it needs `libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev
  libxi-dev libgl-dev`.
- `external/taktwerk` — git submodule, the foundation. **Never edit it here**; a change to taktwerk is made in its
  repository, and the submodule is then moved to that commit. A parent project may have added taktwerk already: then its
  targets are used (the check for `takt::base` in `CMakeLists.txt`) and this one may be empty.
- `external/letterwerk` — git submodule, for picture banners; only its core is built, and it takes the taktwerk above. It
  needs its `external/stb`. Never edit it here; shared with a parent project in the same way.
- `external/imgui` (v1.91.9-docking), `external/glfw` (3.4), `external/libssh2` — git submodules, third-party: never edit
  them; they are built with their warnings off.
- `hemmwerk` — git submodule, the merge gate; never edit it here. `gate/` has its settings for this project, `fuzz/` the
  fuzz targets: a new parser in the core gets one, and an entry in `gate/gate.toml`. `LOGW_HEMMWERK`, off by default,
  builds with the frozen flags of the gate; only the gate turns it on.
- `local/` (ignored by git) — your own log files, banners and pictures for trying the tools.

## Rules
`external/taktwerk/AGENTS.md` has taktwerk's rules. logwerk's targets link `takt::options` (the same warnings, no
exceptions, no RTTI) and follow the same style. logwerk has two sides with different rules:

- **The producer path** — every call an application makes to log (`log()`, `info()`, … and what they call):
  taktwerk's real-time rules hold **without exception**, because logwerk's users include real-time threads.
  No heap, no lock, no I/O, no formatting, a bounded number of steps; a full queue drops the record and
  counts it. These functions are marked `TAKT_NONBLOCKING`, so that Clang checks what they call. Records cross threads only through taktwerk's queues.
- **The consumer side** — draining, the log store, layout, rendering, the terminal, the GUI. This is
  application code: heap (`std::string`, `std::vector`) is allowed where the size comes from
  data, but every buffer has a capacity from the configuration (history lines, banner size, line length) that
  is checked before allocating, so that no input can grow memory without bound. It may block (terminal
  writes), but never while a producer could wait on it.
- **Everything:** no exceptions, no RTTI, everything `noexcept`. Errors are `takt::Status`:
  `kInvalidArgument` for a bad argument or malformed input, `kResourceLimit` for a size above a limit,
  `kNotSupported` where the terminal lacks a feature, and the file functions' codes (`kNotFound`, …) for
  files. `takt::Result<T>` cannot hold a `std::string` or `std::vector` (it needs nothrow copies): return a
  `Status` and fill an out-parameter.
- **Every loop has a bound**, and parsers (log lines read from a file or a pipe, escape sequences, banner
  files) never read past the end of their input.
- **Time** comes from `takt::MonotonicClock`. A wall-clock time shown to people (the header's "latest" time)
  is read once when the record is drained, on the consumer side, never on the producer path.
- **Terminal text:** text from a record is sanitised before it reaches the terminal (control characters and
  escape sequences never pass through: a log line must not move the cursor or break the header). Widths are
  counted in terminal cells of UTF-8 text, not bytes.
- Floats: no `==` on computed values (`takt::approx_equal`, in tests too), float→int through
  `takt::saturating_cast`/`saturating_round`, no `-ffast-math`.
- Portable code only: MSVC has no `M_PI` and no `__builtin_*` functions. Platform code sits in
  `#if defined(_WIN32)` blocks or `_posix`/`_win32` files next to each other, so both stay in step; public
  headers never include `<windows.h>`.
- Style: 4 spaces, 120 columns, `lower_case` functions, `CamelCase` types, `kConstant`, `member_`, brace
  initialisation, braces on every branch, fixed-width integer types, `[[nodiscard]]`, `final` classes.
  `.clang-format` is taktwerk's. MISRA C++:2023 style as in taktwerk: a deviation gets a
  `// Deviation (MISRA C++:2023 Rule X.Y.Z): reason` comment.
- All builds are warning-free (`-Werror`, `/WX`; in `tidy`, `.clang-tidy` makes every warning an error).
- Never commit a picture, font, banner or log you do not own; test data is made by the tests or for this
  project.

## Build & test
```bash
cmake --preset gcc-debug && cmake --build --preset gcc-debug && ctest --preset gcc-debug
```
- From Windows, Linux presets run in WSL from a copy of the tree (building on `/mnt/c` is slow):
  `MSYS_NO_PATHCONV=1 wsl bash scripts/build-wsl.sh gcc-debug asan` (copies to `~/logwerk-work/<directory name>`).
- Windows: `scripts\build-msvc.bat msvc-debug` (also `msvc-release`, `msvc-asan`; it loads Visual Studio).
- Before finishing a change: `gcc-debug`, `gcc-release`, `clang-release`, `asan`, `tsan`, `tidy`, `gcc-release-32`,
  `msvc-debug` and `msvc-release`. All warning-free, all tests passing.
- The merge gate must pass too: `python3 hemmwerk/checks/run.py` on Ubuntu 26.04 (docs/GUIDE.md, "The merge gate"). A
  result that is ignored on purpose needs a comment with the reason. To update hemmwerk, change the submodule and the
  commit in the three workflows that call it together.
- The views are checked by eye too: the tests cover the layout and the rendered frame as text, but resizing is confirmed by
  running `logwerk demo` in a real terminal (Windows Terminal, conhost and a Linux terminal), and `logwerk-gui demo`.
- `scripts/build-wsl.sh` builds with two jobs unless `CMAKE_BUILD_PARALLEL_LEVEL` says otherwise: GCC can crash when
  memory runs out.
