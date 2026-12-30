# logwerk

```text
██╗      ██████╗  ██████╗ ██╗    ██╗███████╗██████╗ ██╗  ██╗
██║     ██╔═══██╗██╔════╝ ██║    ██║██╔════╝██╔══██╗██║ ██╔╝
██║     ██║   ██║██║  ███╗██║ █╗ ██║█████╗  ██████╔╝█████╔╝
██║     ██║   ██║██║   ██║██║███╗██║██╔══╝  ██╔══██╗██╔═██╗
███████╗╚██████╔╝╚██████╔╝╚███╔███╔╝███████╗██║  ██║██║  ██╗
╚══════╝ ╚═════╝  ╚═════╝  ╚══╝╚══╝ ╚══════╝╚═╝  ╚═╝╚═╝  ╚═╝

   trace ───── debug ───── info ───── warn ───── error ───── fatal
```

**The ship's log for C++17.** Logwerk writes down what your program does without slowing it down, and shows it live: the
count and the latest record of every level stay on top, the logs flow below. It is a library, a terminal program and a GUI
for Linux and Windows.

*(Log + Werk: German for a ship's "log" + "works". It keeps the book; you keep the course.)*

<p align="center">
  <img src="docs/logbook.svg" width="560" alt="A window with a count and a bar for each log level on top and lines of logs below">
</p>

## What's on board

| Part | What |
|---|---|
| `logw::core` | The C++17 library: a lock-free logger, levels, the store, filters, formats, themes and the layout |
| `logwerk` | The terminal: your program's logs, a file or a pipe, under a header that never scrolls away |
| `logwerk-gui` | The window: many sources at once, commands here and over SSH, file transfer, gdb; Dear ImGui |

```text
    .----------------------.                       .----------------------.
    |     YOUR THREADS     |   ===[ o o o o ]==>   |      THE VIEW        |
    |  log.warn("...", x)  |    lock-free queue    |  formats and draws   |
    '----------------------'                       '----------------------'
        never wait, never allocate                     may take its time
```

A full queue drops the record and counts it, and the header tells you. Nothing is lost in silence.

## Cast off

```bash
logwerk demo                                  # some threads that log at every level
my-program 2>&1 | logwerk tail -              # the output of any program; levels are guessed
logwerk tail app.log --search=timeout --filter
logwerk-gui tail app.log --autosave=errors.csv --autosave-levels=ERROR --autosave-levels-only
```

Lines of your own shape? Describe them once in `logwerk-format.conf`. Levels of your own? `logwerk-levels.conf`.

In your program:

```cpp
logw::Logger<4096U> g_log{};                         // static storage: it embeds its queue
g_log.warn("cycle {} overran by {} ns", cycle, ns);  // any thread, real-time ones too
```

[The guide](docs/GUIDE.md#using-logwerk-in-your-program) shows how to put the view on it.

## Set it up

Linux needs GCC 9+ or Clang 10+, CMake 3.21+ and Ninja; Windows needs Visual Studio 2022 or newer with
"Desktop development with C++".

```bash
git clone https://github.com/Emre-Balci/logwerk.git
cd logwerk
git submodule update --init
git -C external/letterwerk submodule update --init external/stb
cmake --preset gcc-debug
cmake --build --preset gcc-debug
ctest --preset gcc-debug
./build/gcc-debug/console/logwerk demo
```

Windows, after the submodules:

```bat
scripts\build-msvc.bat msvc-debug
build\msvc-debug\console\logwerk.exe demo
```

The other presets, and the packages that the GUI and SSH need on Linux, are in [the guide](docs/GUIDE.md#build).

## Read on

- **[The full guide](docs/GUIDE.md)**: every option, formats, levels, banners, the GUI, building
- **[The architecture](docs/ARCHITECTURE.md)**: the threads, the groups, and what happens on a resize
- **The siblings**: **[taktwerk](https://github.com/Emre-Balci/taktwerk)** keeps the beat underneath,
  **[letterwerk](https://github.com/Emre-Balci/letterwerk)** sets the banners, and
  **[hemmwerk](https://github.com/Emre-Balci/hemmwerk)** decides what gets merged

```text
        |\
        | \        Day 412. Wind steady, 3 warnings, no errors.
        |  \       The crew blames the compiler.
    ____|___\____
    \           /
  ~~~\_________/~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
```

[MIT](LICENSE). No logs were felled; they were only read.
