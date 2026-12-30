# logwerk: the full guide

A C++17 logging library with levels, and two views of its logs: a terminal (`logwerk`) and a window (`logwerk-gui`), for
Linux and Windows. It is built on [taktwerk](https://github.com/Emre-Balci/taktwerk), and draws its picture banners with
[letterwerk](https://github.com/Emre-Balci/letterwerk).

- **The terminal** is split in two. A **header** stays at the top: an ASCII-art banner (or a picture turned into ASCII
  art) and, for each level, its count and its latest record. Below it, the **logs** flow in real time. Resizing the
  terminal lays both out again.
- **The GUI** shows the same two parts in a window, runs commands here and over SSH, copies files and debugs with gdb.

Levels: `TRACE`, `DEBUG`, `INFO`, `WARN`, `ERROR`, `FATAL`, and [your own](#levels-your-own-and-the-ones-you-keep).
Logging from an application's threads, real-time ones included, never blocks or allocates: records go through a bounded
lock-free queue and are formatted and shown by logwerk's own thread.

[Building](#build) is at the end, and so is [using it in your program](#using-logwerk-in-your-program).

## Trying it: `logwerk demo`

```bash
logwerk demo
logwerk demo --banner=none --level=info
logwerk demo --snapshot=100x16
```

`demo` starts several threads (3 by default) that log at every level, and shows them. Resize the window while it
runs: the header and the logs are laid out again. `q` or Ctrl+C quits; `/` searches, and the other keys are in
"Search, filter, filter out, export" below.

The screen:

- The banner sits beside the six level rows when the window is wide, above them when it is narrow, and is hidden
  when it is short.
- Each level row shows its name, its count, the time of its latest record and that record's message.
- Under the header there is a separator line.
- Below it the newest logs, the last one at the bottom. A line longer than the width is cut with "…".
- Make the window taller and the older lines come back: `--history=N` sets how many are kept (10000 by default).

The last command above prints one screen of that size as plain text and exits, so it needs no terminal; it draws
after `--count=N` records (50 by default). `logwerk help demo` lists every option.

## Showing another program's logs: `logwerk tail`

Two ways to start it:

```bash
my-program 2>&1 | logwerk tail -    # standard input, until it ends
logwerk tail app.log                # a file, followed as it grows
```

A followed file is read again from the start when it is truncated. `q` or Ctrl+C quits. Keys still work while
standard input is a pipe: they are read from the terminal, not from the pipe (the keys are below).

### Search, filter, filter out, export

The keys of `demo` and `tail` work on the logs as the GUI's toolbar does (below):

| Key | What it does |
|---|---|
| `/` | Search: type a text, Enter finds it. Its places are marked in the lines (the current match's in another colour), and its newest match is shown in the middle of the logs. Esc closes the prompt. |
| `n` / `N` | The match before (older, up) / after (newer, down), round at the ends. |
| `f` | Filter: only the lines with the search are shown; `f` again shows every line. |
| `c` | Match case on or off: for the search, and for the words `x` adds after it. |
| `x` | Filter out: type a word, Tab chooses where it is looked for (anywhere, the message, or one column of a format file), Enter hides the lines that have it. |
| `X` | Shows again the lines the last word hid. |
| `1` … `9` | Hides or shows a level, in the levels' order (`1` is the lowest); `0` shows every level. |
| `e` | Export: the lines shown, in order, to a file (`.csv`: CSV, else text, as the GUI's Export). A file that exists is replaced only after a second Enter. |
| Up, Down, PgUp, PgDn, Home | Scroll back through the history; End, or scrolling down to the bottom, follows the newest lines again. |
| Esc | Clears the search. |
| `?` | Lists the keys. `q` (or Ctrl+C) quits. |

In a prompt, Backspace removes a character and Ctrl+U the whole text. While a search, a hidden level or a word is in
use, or the logs are scrolled back, the last row shows it (for example
`search "timeout": 3/17, filtered  ·  hiding "heartbeat"  ·  levels off: TRACE  ·  line 120 of 951 (End follows)`).

The same can be given at the start, also with `--snapshot`:

```bash
logwerk tail app.log --search=timeout --filter --hide-levels=trace,debug
my-program 2>&1 | logwerk tail - --filter-out=heartbeat --filter-out=ping --export=shown.csv
logwerk tail app.log --snapshot=100x30 --search=error --filter --export=errors.txt   # no terminal
```

- `--search=<text>` (`--match-case`, and `--filter` to show only its lines).
- `--filter-out=<text>`, as many times as needed (up to 64): hides the lines with it, anywhere in them.
- `--hide-levels=<level>,...`.
- `--export=<file>`: when the command ends (after `q`, or after a snapshot's screen), the lines then shown are
  written to the file and `export: N lines to <file>` is printed.

### Saving the lines as they come: `--autosave`

`demo` and `tail` save every line they show to a file with `--autosave`, as the GUI's Autosave does (below), with
the same options:

```bash
logwerk tail app.log --autosave=logs/app.txt --autosave-every=500 --autosave-levels=ERROR,WARN
my-program 2>&1 | logwerk tail - --autosave=errors.csv --autosave-levels=ERROR --autosave-levels-only
logwerk tail app.log --snapshot=80x24 --autosave=app.csv    # the whole file to CSV, no terminal
```

- `--autosave-every=N`: the file is written each time N lines have come (1 to 1000000, 1000 by default).
- `--autosave-new-file`: each batch goes into a numbered file (`app-0001.txt`, …) instead of the end of one file.
- `--autosave-levels=<level>,...`: those levels get a file of their own too (`app.ERROR.txt`);
  `--autosave-levels-only` leaves out the main file.
- A name ending in `.csv` saves CSV, any other name text.

The separator line under the header shows what was saved and to which file, or, in red, why autosave stopped (a
missing folder, a full disk). When the command ends, the lines gathered since the last batch are written and a
line such as `autosave: 2357 lines saved, last file logs/app.txt` is printed. If a file could not be written, it
says so and the command exits with an error.

### Levels: guessed, or by a format file

By default each line's level is **guessed**. The first level word near the start of the line (in its first 96
bytes) decides: a word such as `trace`, `debug`, `info`, `warn`, `warning`, `error`, `err`, `fatal` or `critical` in
any case, or a bracketed letter such as `[E]` or `[W]`. A line without one is INFO. The whole line is the
message.

A **format file** describes the lines instead:

```
# logwerk-format.conf
format = {time} [{level}] {message}
format = {level}: {skip} - {message}
format = {time} [{object} {level}] {message}
level.WARN  = W, WRN
level.ERROR = E, ERR, FAIL
```

- Give it with `--format=<file>`; otherwise `logwerk-format.conf` in the working directory is used when it is
  there, and in logwerk-gui then the one Settings > Format saved in your settings folder. `--format=none` always
  guesses.
- In logwerk-gui, **Settings > Format** edits the format file in use (or, with none, creates
  `logwerk-format.conf` in your settings folder): it checks the text as you type, with the line of a mistake, and
  shows how a line you paste is read (pattern matched or guessed, its level, columns and message). "Apply" uses it
  for the commands started from then on (and the logs show its columns), "Apply and save" also writes the file,
  "Undo changes" reads the file again, and "Guess every line" turns the format off until the next start.
  `--settings=format` opens that page.
- The `format` lines are tried in order; the first one that matches decides.
- `{time}` and `{skip}` are matched and ignored, `{level}` is the level word, `{message}` is the message. A
  pattern without `{message}` makes the whole line the message. `{{` and `}}` are literal braces. Spaces around
  the level and the message are trimmed.
- Any other name in braces, such as `{object}` or `{thread}`, is a **column**: its value is shown between the
  level and the message, each column as wide as its widest value so far (at most 32 cells; longer values are
  cut). The search box finds text in columns too, and exports have them (`.csv`: one field per column, named in
  the header). Names are 1 to 24 letters, digits, `_`, `-` or `.`, shown as written; at most 8 columns per file.
  Several patterns may share a column, and a line whose pattern lacks one shows it empty. `{Level}`, `{TIME}`
  and the like are an error, not columns.
- `level.<LEVEL>` lines add words for a level; here `W` and `WRN` mean WARN.
- A line that no pattern matches is guessed, so stack traces and stray lines still show.
- A mistake in the file stops the command, with the line number of the mistake.
- The time shown is when the line was read, not the time inside it.

[core/include/logw/log/line_format.hpp](../core/include/logw/log/line_format.hpp) has the exact rules and limits.

`--snapshot=<columns>x<rows>` reads the whole input and then prints one screen as plain text, with no terminal.
The other options (`--history`, `--fps`, `--min-log-rows`, `--max-line`, `--no-color`, `--no-time` and the banner
ones) are the same as in `demo`; `logwerk help tail` lists them all.

## Levels: your own, and the ones you keep

logwerk has six built-in levels: `TRACE`, `DEBUG`, `INFO`, `WARN`, `ERROR`, `FATAL`. A **levels file**
(`logwerk-levels.conf`) changes them: keep the ones you need, remove the others, add your own. At most 16 levels in
all, names of 1 to 12 letters.

```conf
# Lowest to highest severity: the header's rows and the filters follow this order.
level = DEBUG
level = INFO
level = NOTICE
level = WARN
level = ERROR
level = AUDIT
words.NOTICE    = note, ntc
color.NOTICE    = #4FC1E9
terminal.NOTICE = bright-cyan
terminal.AUDIT  = black on yellow
emphasis.AUDIT  = yes
default         = INFO
removed         = hide
```

- `level = NAME` adds a level after the ones before it, so the file is the order of severity, lowest first: the
  header's rows, the filters and `--level` follow it. The six built-in names (in any case) are the built-in levels
  and any other name is a new level; a built-in level not listed is **removed**. Here TRACE and FATAL are removed
  and NOTICE and AUDIT are new.
- `words.NAME` adds words that find the level in a line, after its own name (and, for a built-in level, after its
  built-in words): `note` and `ntc` are NOTICE here. At most 8 words per level, each of 1 to 16 letters.
- `color.NAME` (`#RRGGBB`) is the level's colour in `logwerk-gui`; without it a built-in level takes the theme's
  colour for it and a new level the next colour of logwerk's palette.
- `terminal.NAME` is the level name's style in `logwerk`: a colour — `default`, `black`, `red`, `green`,
  `yellow`, `blue`, `magenta`, `cyan` or `white`, each also after `bright-` — then `on` and a second colour, then
  `bold`, then `dim`, in that order and each at most once.
- `emphasis.NAME` (`yes` or `no`) is whether the level's messages stand out as ERROR's and FATAL's do.
- `default = NAME` is the level of a line whose level is not found. Without that line: INFO when INFO is listed,
  else the first level of the file.
- `removed` is what happens to a record of a level that is not listed: `hide` (the default) drops it — neither
  counted nor shown — and `default` shows it at the default level.

A name or a word given twice is an error, and a mistake in the file stops `logwerk` with the line number of
the mistake. [core/include/logw/level/level_set.hpp](../core/include/logw/level/level_set.hpp) has the exact syntax
and limits.

A removed level's built-in words are still recognised in piped lines (when no level in use claims them), so its own
lines are hidden too rather than shown as INFO.

Where the file is read:

- `logwerk`: `--levels=<file>`, or `--levels=none` for the built-in six; without the option,
  `logwerk-levels.conf` in the working directory when there is one.
- `logwerk-gui`: `--levels=<file>|none`, then the settings file's `levels` key, then `logwerk-levels.conf` in your
  settings folder (what Settings > Levels saves), then `logwerk-levels.conf` in the working directory.

`--level=<name>` takes any level in use — its name or one of its words — and is the lowest level logged, by the
file's order: `--level=notice`. With a levels file that has levels of your own, `demo` logs one record in 8 at one of
them, so the change shows at once.

In a format file, `level.<NAME>` may name your levels too: `level.NOTICE = note, ntc` adds words to NOTICE.

From C++ a level of your own is an id: `custom_level(0)` is the first new level of the file, `custom_level(1)` the
second, and so on (ids 6 to 15; the built-in levels keep 0 to 5, so `info()` and `Level::kWarn` work unchanged). To
log at one, and to make the lowest level logged follow the file's order:

```cpp
g_log.log(logw::custom_level(0), "user {} logged in", id);
g_log.set_enabled_levels(levels.mask_from(level));  // levels: the LevelSet of the file
```

`levels.mask_from(level)` is the set of that level and the levels above it in the file's order.
`set_min_level()` compares ids instead, which counts your levels as above FATAL.

## Banners

- `--banner=<file>`: an ASCII-art text file for the header, at most 64 rows and 400 columns — for example one
  made with [letterwerk](https://github.com/Emre-Balci/letterwerk).
- `--banner=none`: no banner.
- With neither, the built-in "LOGWERK" banner.
- `--banner-image=<picture>`: a PNG, JPEG, GIF, BMP or PNM picture, drawn as ASCII art by letterwerk's library at a
  size that fits the header, and drawn again after every resize. `--banner-rows=N` (1 to 64, default 8) is its
  largest height.
- `--banner-text=<text>`: your own text in big letters, drawn exactly like the built-in banner (the built-in one
  is `--banner-text=LOGWERK`). `\n` in the text starts a second line. Letters, digits and common signs are drawn;
  lower case is drawn as upper case, and ç ğ ı ö ş ü as c g i o s u. You can change how it looks:
  - `--banner-font=logwerk|block|big|<file.flf>`:
    - `logwerk` (the default): the built-in banner's style, 3 rows high.
    - `block`: letterwerk's 5×7 font in half blocks, 4 rows high.
    - `big`: letterwerk's 5×7 font with one character per dot, 7 rows high.
    - a FIGlet font file (`.flf`) you have: drawn by letterwerk at full width. No FIGlet font is shipped.
  - `--banner-spacing=N`: columns between letters, 0 to 8 (default 1).
  - `--banner-ink=<character>`: the character of `big`'s dots (default `#`).

`--banner` and `--banner-text` exclude each other, and either can go with `--banner-image`: the picture and the
text then make one banner. `--banner-layout=right|below|above` says where the text goes (`right` by default):

```bash
logwerk demo --banner-image=logo.png --banner-text="MY SERVICE"
logwerk-gui tail app.log --banner-image=logo.png --banner=title.txt --banner-layout=below
```

The picture gets the room the text leaves and is drawn again at every size; when there is no room for it, the text
is shown alone. In the GUI the picture is shown as itself, the text beside, under or over it. The settings file's
keys of the same names do the same (`banner-layout = below`).

Picture banners, and the `block`, `big` and FIGlet styles, need the `external/letterwerk` submodule. Without it logwerk
builds without them; the CMake option `LOGW_PICTURES` is `AUTO` by default, `ON` requires letterwerk and `OFF` never
builds picture banners.

## The GUI: `logwerk-gui`

The same two parts as the console, in a window. The **header** stays on top: the banner and, for each level, its
count, the time of its latest record and that record's message. Below it the **logs**, the newest at the bottom.

```bash
logwerk-gui demo
logwerk-gui tail app.log
my-program 2>&1 | logwerk-gui tail -
```

With no command the window opens empty and the "Run a command" section is open: `logwerk-gui` no longer runs
`demo` by default, so ask for it with `logwerk-gui demo`. `--run=<command>` starts a command on this machine when
the window opens; give it several times to start several, each a source of its own. The options are logwerk's:
`--banner=<file>|none`, `--banner-image=<picture>` (shown as the picture itself, scaled to the header, not as
ASCII art), `--history=N`, `--level=<min>` (`demo`), `--threads=N` and `--rate=N` (`demo`),
`--format=<file>|none` and `--max-line=N` (`tail`).

The fields of "Over SSH" can be given on the command line too, as the settings file's `ssh.*` keys (below) with the
same values: `--ssh-host=<host>`, `--ssh-port=N`, `--ssh-user=<user>`, `--ssh-password=<password>`,
`--ssh-command=<command>`, and `--ssh-connect` (or `--ssh-connect=yes|no`) to connect and run the command when the
window opens. Each one wins over its key in the settings file. For example:

```bash
logwerk-gui --ssh-host=192.168.1.10 --ssh-user=me --ssh-command="tail -f /var/log/syslog" --ssh-connect
```

The fields of "Debug over SSH" likewise, as the `debug.*` keys: `--debug-program=<path>`,
`--debug-arguments=<arguments>`, `--debug-folder=<path>`, `--debug-gdbserver=<command>`, `--debug-gdb=<command>`,
`--debug-symbols=<file>`, `--debug-sysroot=<folder>`, `--debug-core=<path>`, and `--debug-command=<gdb command>` as
often as needed (they replace the file's `debug.command` lines). See "Debugging with gdb" below.

**Saved commands:** each Command field ("On this machine" and "Over SSH") has a list button right of it. Choose a
command there to put it into the field; "Save" adds the field's command to that tab's list, and "Remove" takes a
saved one out again. What you save is kept in `commands.conf` in your settings folder (`%APPDATA%\logwerk`,
`~/.config/logwerk`), so the lists are there at the next start. To start with commands on a machine that has never
saved any, give them on the command line or in the settings file (below), as many as needed; they are listed first,
for that run, and the file is never changed by them:

```bash
logwerk-gui --local-saved-command="make all" --local-saved-command="./build/app --verbose" \
           --ssh-saved-command="tail -f /var/log/syslog" --ssh-saved-command="journalctl -f"
```

Each list holds at most 64 commands; one already in it is not added twice.

**About `--ssh-password`:** while logwerk starts, other users of the machine can see a command line's arguments in
the list of processes (`ps`, Task Manager), and your shell may keep it in its history. logwerk overwrites it in its
own copy once read (on Linux `ps` then shows zeros), but Windows keeps its own copy. Prefer "Remember password".

**Every section is dockable.** The Header, "Run a command", the Toolbar and the Logs are each a window of its own.
Their tab bars are hidden at first: the small triangle in a section's top-left corner shows its tab bar (click it
again to hide it), and dragging the triangle or the tab moves the section beside, above or below another, onto
another as one more tab, or out of the window's layout as a floating window. Drag the line between two sections to
share the room differently. Two sections tabbed together always show their tab bar. The Debugger's panes (below),
Help, Settings and About dock the same way. The places are kept for the next start in `layout.ini` in your
settings folder (`%APPDATA%\logwerk`, `~/.config/logwerk`); Settings > Look > **Reset layout** puts every section
back. At the first start (and with `--screenshot`) each section has a row of its own, from the top: the Header,
"Run a command", the Toolbar and the Logs.

**The Header, "Run a command" and the Toolbar are as tall as their content**, so they never leave empty space:
"Run a command" grows and shrinks with its tab and its list of commands, the Toolbar gains a row when it wraps, and
the Header grows when its banner moves above the level rows. The Logs (and any other window docked with them) get
the rest. The line under such a section cannot be dragged, since its content sets it. When a section's content
needs more than its share of the window (the Header 45%, "Run a command" 40%, the Toolbar 30%), it gets that share
and a scrollbar, and you can then drag its edge to give it more. A section floating on its own is as tall as its
content and you choose its width; one docked beside the Logs, or tabbed with them, has the height of that place.

**Collapsing a section.** The arrow at the top right of the Header, "Run a command" and the Toolbar collapses the
section to its title row, and the other sections take its room; click the arrow (or the title) again to open it.
Collapsed, the Header still shows the level counts on its title row, "Run a command" the profile in use and how
many commands run, and the Toolbar which source it is on. The Header and the Toolbar open at every start; whether
"Run a command" is collapsed is kept in `layout.ini` with the places. Reset layout opens every section again.
`--collapse=header,run,toolbar` (any of them, or `none`) collapses them from the start. Floating windows (Help, Settings, About, the Debugger, a source's logs window when
it floats) collapse as any window does: the arrow in their title bar, or a double click on it.

The window can be resized freely: the banner sits beside the level rows when the Header is wide enough, above them
when it is narrow (the Header grows for it), and is hidden only when the Header cannot be that tall (its share of
the window, or a place whose height is not its own). The toolbar wraps onto more lines in a narrow section.

The toolbar has:

- With two sources or more, the Source list: which source the header and the toolbar show ("Several sources").
- A checkbox per level to show or hide it.
- A search box that **finds** text without hiding any line: every line that contains it (in the message or a
  column) is tinted and the text is marked in it. A new search makes the newest match current: it is outlined and
  scrolled into the middle (Follow turns off). The up and down arrows beside the box, or Shift+Enter and Enter in
  it, go to the match before (older) and the next (newer), round at either end; "3/17" says which match is current.
  Letters match without regard to case unless "Match case" is ticked.
- "Filter", which shows only the lines that contain the search (lit while it does); the current match stays in
  view when it is turned on or off.
- "Filter out", which hides the lines that contain words you choose (below). It is lit, with their number, while
  there are any.
- "Follow", which keeps the newest line in view. Scrolling up turns it off; ticking it jumps back to the end.
- "Clear", which empties the logs and the counts (of the source shown: see "Several sources").
- "Export...", which saves the lines shown (the level boxes, Filter and Filter out choose them) to a file: a
  path, a "Browse..." button for the system's Save dialog (zenity or kdialog on Linux), and the format.
- "Autosave", which saves every line that arrives to files as it goes (below).
- How many lines are shown, how many are held and how many were dropped.

### Several sources

The window can show the logs of several programs at once: the one it was started with (`demo`, or `tail` of a file
or a pipe), any number of commands from "Run a command" (on this machine and over SSH, up to 16 at once) and a
debugging run. Each source keeps its own lines and counts.

- The Logs section is **All**: every source's lines together, as they arrive. Hover a line to see which source it
  came from.
- Once there are two sources, each also gets a **logs window of its own**, named after it (the command, the file,
  `demo`, `gdb: <program>`), with its state and its counts per level on top. They open as tabs beside All; drag a
  tab out to see two sources side by side, or anywhere else, as any section. Its X closes the window (the source
  goes on); "Show" in "Run a command", or choosing it in the Source list, opens it again.
- The **Header and the Toolbar follow the source whose logs window you used last** (clicked, or its tab chosen):
  its counts and latest lines, its level boxes, search, Filter, Filter out, Follow, Clear, Export and Autosave. The
  Toolbar's first control, the **Source list**, shows which one it is, and choosing All or a source there does the
  same. Each source has its own search and filter, so what is typed for one does not hide the lines of another.
- Clear empties the source shown (in All, All only: the sources keep their lines). Autosave and Export save that
  source's lines; `--autosave` and `--export` save All's.
- "Remove" (on an ended command's line) removes the source and its window; its lines stay in All.
- **Right-click a line** (in All or a source's window) to copy it: "Copy line" copies its time, level, columns
  and message as Export writes them, "Copy message" only the message.

Every source holds up to `--history` lines, and All as many again: with many sources and a large history, memory
grows with them.

### Filter out

"Filter out" opens a dialog that hides lines by words, as many as you need. For each word choose where it is looked
for — **anywhere** (the message and every column), **in the message**, or **in one column** of your format file
(`{object}`, `{thread}`, …) — and whether its case must match; then "Add" (or Enter, which leaves you in the field
for the next word). Each word is listed with a "Remove" button, and "Remove all" clears them. A line containing any
of them is hidden whatever the search and Filter show. They apply to the lines already held and to those that
arrive; Export saves what is shown, while Autosave still saves every line.

### Autosave

"Autosave" in the toolbar saves **every line that arrives**, whatever the level boxes, Filter and Filter out show,
in the formats of Export (below: a name ending in `.csv` saves CSV, any other text). Its dialog asks for:

- **the file**, e.g. `logs/app.txt`;
- **N**: the file is written each time N new lines have come (1000 by default);
- **Append to one file** (the default): each batch of N lines is added to the end of the file, which is created
  when missing and kept across runs; or **New file every N lines**: each batch goes into a numbered file of its own,
  `app-0001.txt`, `app-0002.txt`, … (numbers already taken by an earlier run are skipped);
- **Every line in this file**, and **a file of its own** for the levels you tick: `app.ERROR.txt` gets the ERROR
  lines, written each time N ERROR lines have come (`app.ERROR-0001.txt` … with new files). Untick "Every line"
  to keep only the level files.

While it runs, the toolbar's status shows how many lines were saved and to which file. Clicking "Autosave" again
stops it, and closing the window too: the lines gathered since the last batch are written first, so none is lost.
A file that cannot be written (a missing folder, a full disk) stops autosave and says why.

Autosave keeps every line even when the window's history (`--history`) has let the oldest go. It can start with
the window:

```bash
logwerk-gui --autosave=logs/app.txt --autosave-every=500 --autosave-levels=ERROR,WARN
logwerk-gui tail app.log --autosave=errors.csv --autosave-levels=ERROR --autosave-levels-only --autosave-new-file
```

`--autosave-every=N` (1 to 1000000, 1000 by default), `--autosave-new-file` for a new file every N lines,
`--autosave-levels=<level>,...` for the levels that get a file of their own, and `--autosave-levels-only` to leave
out the main file. The settings file's `autosave` keys (below) do the same at every start; `--autosave=none` turns
them off for one run.

### Exporting

The two formats carry the full date and time of each line (local time):

- **Text (.txt)**, one line each, as the logs pane shows them: `2026-11-25 14:03:21.123 WARN  disk almost full`.
- **CSV (.csv)** for spreadsheets: a `time,level,message` header, then `2026-11-25 14:03:21.123,WARN,"disk almost
  full"`. It follows RFC 4180 (quotes doubled inside quoted messages, lines ending in CR LF) and starts with a UTF-8
  byte order mark so that Excel reads accented letters right. A message that starts with `=`, `+`, `-` or `@` gets
  a `'` in front of it, so that a spreadsheet does not run it as a formula.

`--export=<file.txt|file.csv>` saves the shown lines when the window closes, in the format of the file's
extension: `logwerk-gui tail app.log --format=my.conf --export=app.csv --screenshot=x.bmp` reads the file, saves it
as CSV and exits.

A mistake in the options is shown in red at the top of the window: on Windows `logwerk-gui` has no console.

**Help, Settings and About:** on Windows click logwerk's icon at the left of the window's title bar: a menu offers
Help, Settings and About logwerk. Anywhere, F1 opens Help, Ctrl+, opens Settings, and the button at the top of Help
opens About (`--help`, `--settings` and `--about` open them at start). The window's own menu (Restore, Move,
Close…) stays on a right click on the title bar or Alt+Space, and has the three items too. On Linux the window
manager keeps the title bar's clicks, so the keys and Help's button are the way.

- **Help** explains the window, the toolbar and exporting, running commands, Settings, the settings file and
  banners, format files, and the options.
- **About** shows logwerk's version, copyright and licence, the libraries it is built with (taktwerk, Dear ImGui,
  GLFW, and libssh2, letterwerk and stb_image when they are in the build) with their versions and licences, and this
  build: the system, the compiler, debug or release, the OpenGL driver and the settings folder. "Copy details"
  puts them on the clipboard, for a bug report.
- **The look:** every section is a rounded card floating on the background, with a soft shadow and a short glowing
  streak of the theme's accent along its top. The Header shows each level's count as a pill in the level's colour,
  and every log row has a slim stripe of its level's colour at the left (brighter for the levels that stand out).
  All of it follows the theme, light themes too.
- **Settings** changes the look, as Notepad++'s Style Configurator does:
  - **Theme:** Dark (the default: near-black with a vivid blue accent), Light, Black, Midnight, Paper, Forest or
    High contrast — drawn for logwerk — or your own theme files: `*.theme` in the `themes` folder of your settings
    folder (`%APPDATA%\logwerk\themes`, `~/.config/logwerk/themes`).
  - **Colours:** the background, text, dim text, fields, accent, borders and each level's colour, each with a
    colour picker; changes show at once. "Reset to the theme's colours" goes back.
  - **Font:** the system's monospace fonts (Consolas, Cascadia Mono, Courier New, Lucida Console, DejaVu Sans Mono,
    Liberation Mono, Ubuntu Mono, Noto Sans Mono, where installed) or any `.ttf`/`.otf` file, and its size (8-48),
    for the logs, the Header's level rows and banner, the format and the Debugger; buttons, labels, tabs and help
    use the system's proportional font at that size × 1.1.
  - **Save** keeps the look for every start (`appearance.conf` in your settings folder). **Save as theme** writes
    the colours as `<name>.theme` in the `themes` folder. **Undo changes** goes back to the saved look.

  A theme file is plain text, like the settings file; it needs only the colours it changes from the built-in
  theme its `name` names:

  ```
  name = Ocean
  color.background = #0A2230
  color.accent     = #2AA198
  ```

  Its keys: `name`, `font`, `font-size`, and `color.` followed by `background`, `text`, `dim`, `frame`, `accent`,
  `border`, `trace`, `debug`, `info`, `warn`, `error` or `fatal`, each `#RRGGBB`.

  Settings has three pages: **Look** (the themes, colours and fonts above), **Levels**, the levels in use (see
  "Levels: your own, and the ones you keep"). On the Levels page the arrows reorder the levels, each has a colour,
  more words and a "Stands out" box; "Remove" takes one out, "Add level" adds one of your own and "Add a built-in
  level" brings a removed one back; under the table are the default level and whether a removed level's lines are
  hidden or shown at the default level. "Apply" uses them at once — the lines already held are routed again — and
  "Apply and save" also writes them to your settings folder. `--settings=levels` opens that page. A third page,
  **Format**, edits the format file (see "Levels: guessed, or by a format file").

The icon is the window's and the task bar's, and on Windows the program's own icon. It is drawn in code for this
project (`gui/src/icon.cpp`); on Windows the build writes `logwerk.ico` from it, so no picture file is kept in the
repository.

It uses a monospace font of the system (Consolas on Windows, DejaVu Sans Mono on Linux) for the logs, the Header's
level rows and banner (so that its block characters show), the format and the Debugger, and a proportional one
(Segoe UI on Windows; Noto Sans, Ubuntu, DejaVu Sans or Liberation Sans on Linux) for buttons, labels, tabs and
help, with the characters it lacks taken from the monospace one. Without a proportional font everything is
monospace; without a monospace one it falls back to Dear ImGui's built-in font. No font is shipped with logwerk.

To check the window from a script:

```bash
logwerk-gui demo --screenshot=frame.bmp --window-size=1280x800 --frames=30
```

It draws the given number of frames (30 by default) at that size, saves the window as a BMP picture and exits.

### Running a command

"Run a command" is a section under the header. Its tabs "On this machine" and "Over SSH" each start a command as a
**source of its own**: every Run or "Connect and run" starts a new one, also while others run, next to `demo` or
`tail` (see "Several sources" below). Up to 16 commands are kept at once, running or ended; "Remove" makes room.

**On this machine:** type a command and press Run (or Enter), or press "Browse..." to pick a program with the system's Open dialog (zenity or kdialog on Linux): its path goes into the field, quoted where needed (a `.ps1` script is run by `powershell -NoProfile -File`), and you can add its arguments before Run. It runs in the system's shell — `cmd.exe` on
Windows, `/bin/sh` elsewhere — so pipes and `&&` work as in a terminal; its standard input is empty. Its output
and its errors become log lines, read like `tail`'s: the format file when there is one, else the guess.

Under the field each command started from the tab has a line: a dot for its state (blue while it runs, yellow while
it connects or stops, red when it failed, grey when it ended), its name, "Show" (its logs window), "Stop" while it
runs — it ends the command and the programs it started — and once it ended "Run again" (on this machine) and
"Remove", then its state in words (running, its exit code, why it failed).

**Over SSH:** host (a name or an IP address), port (22), user, password and command, then "Connect and run". The
command runs in the user's shell on the server, in a pseudo-terminal as with `ssh -t` (so its lines arrive as they
are written); its output and errors become log lines the same way. Each "Connect and run" opens a connection of its
own, so several commands can run on one server or on several.

"Stop" on an SSH command's line first ends the command on the server, then the connection, still showing what the
command writes meanwhile:

1. It sends the command and what it started the signal TERM.
2. A second later, if it still runs, KILL.
3. A second after that, it closes the command's terminal, which the server then hangs up (SIGHUP). This is for
   servers that refuse signals: OpenSSH before version 9 refuses them for a root login.

Its line then says how it ended. Only a server that grants no terminal and refuses signals can leave the command
running; the line then says so.

The first time a server is used, its key is not in your `known_hosts` file, so a question shows the key's
fingerprint (`SHA256:…`). Compare it with the server's own (`ssh-keygen -lf` on its host key file) and choose
"Trust and remember" (the key is added to `~/.ssh/known_hosts`, `%USERPROFILE%\.ssh\known_hosts` on Windows),
"Trust once" (this connection only) or "Cancel". If the server's key has changed since, logwerk refuses to
connect. As with OpenSSH, a server with several host keys is asked first for a type `known_hosts` already has for
it, so a host you accepted with `ssh` is known to logwerk too, and only keys of the same type are compared: a
host known by its ECDSA key that shows another type is asked about, not refused. An accepted key is appended to
`known_hosts`; the rest of the file is left as it was.

The password stays in its field (masked) for the next Connect or Send until you clear it; the copy each connection
logs in with is wiped from memory after the login, and the field's when the window closes. Tick "Remember password"
to keep it for that `user@host:port`: it is filed in the system's own credential store, never in a file of
logwerk's — Windows' Credential Manager (encrypted for your Windows account), or on Linux the desktop's keyring
(GNOME Keyring or KWallet) through `secret-tool` (`sudo apt install libsecret-tools`; without it the box is greyed
out). It is remembered only after a successful login, so a mistyped password is never kept. Next time leave the
password empty and the remembered one is used; "Forget" removes it (on Windows you also see it, and can remove it, in
Credential Manager as "logwerk SSH user@host:port"). With an empty password and nothing remembered, logwerk tries
the keys of a running ssh-agent.

On Windows, logwerk's SSH cannot use a server that has only an Ed25519 host key: Windows' own crypto, which logwerk
uses there, lacks it. Such a server is refused with a message saying so. Servers with an ECDSA or an RSA host key
work. On Linux all three work.

### Profiles

The row over the tabs of "Run a command" saves **every field of all four tabs together** under a name, and loads them
back in one click: the command of "On this machine", the server and command of "Over SSH", the paths of "File
transfer" and the whole setup of "Debug over SSH".

- **Save as...** asks for a name (letters, digits, spaces, `_`, `-` and `.`) and saves the fields under it; a
  profile of that name is replaced.
- **Profile** lists the saved profiles: choosing one fills every field with it (a field the profile leaves empty is
  cleared) and makes it the current profile.
- **Save** writes the fields into the current profile again; **Remove** deletes it (the fields stay).
- `--profile=<name>` loads a profile when the window opens; `--ssh-*` and `--debug-*` options given too still win.

**The password is never saved in a profile.** Loading one clears the Password field, since it belonged to the server
before; tick "Remember password" to keep a server's password in the system's credential store, which an empty field
then uses. Each profile is a file `<name>.conf` in the `profiles` folder of your settings folder (`%APPDATA%\logwerk`,
`~/.config/logwerk`), in the settings file's syntax (below): its `local.command`, `ssh.*`, `transfer.*` and `debug.*`
keys. Paths of this machine are saved as absolute paths.

### Export and import every setting

**Export settings...** and **Import settings...**, at the end of the Profile row, take all of logwerk's settings to
another machine in one file (`logwerk-settings.txt` by default):

- **Export settings...** lists what your settings folder holds and saves the parts you tick: the settings file
  (`logwerk-gui.conf`, without any `ssh.password` line), the profiles, the saved commands, the "Open with" editors, the
  levels, the format, the look (theme, colours, font), your theme files, and the layout as it is at that moment.
- **Import settings...** reads such a file, lists its parts with what each would replace, and writes the ones you
  tick into this machine's settings folder. Profiles and theme files of other names stay; the single files are
  replaced. It warns about a file that would be refused, and about what runs on its own: a settings file with
  `local.run` or `ssh.connect`, and the programs "Open with" starts. **Only import settings from someone you trust.**
- Profiles, saved commands and editors are ready at once; the settings file, the levels, the format, the look, the
  theme files and the layout take effect at the next start (an imported layout is not overwritten when logwerk
  closes).
- **Never in the file:** a password (tick "Remember password" again on the other machine), `known_hosts`, and the
  files the settings point to elsewhere (a banner picture, a FIGlet font, gdb's symbols and sysroot). Paths of this
  machine are kept as they are, so fix them on the other machine if its folders differ.

The file is text: a `logwerk-settings 1` line, then each file as `file <size> <path>` followed by its bytes, then
`end`. Only the settings folder's own files are accepted on import (no other folder, no `..`).

### File transfer

"File transfer" is a tab of "Run a command", beside "Over SSH". It copies files to and from a
server by SCP, as the `scp` command does, with the server's fields at its top: host, port, user and password — the
same fields as "Over SSH", shown in both — and the same host key question. It has three tabs:

- **Upload:** a file of this machine ("Browse..." picks it with the system's Open dialog) and a folder on the
  server ("To folder"; empty is your home folder; its "Browse..." lists the server's folders). The file keeps its
  name there and replaces a file of that name (mode 644). "Upload" (or Enter in the folder field) copies it.
- **Download:** the file's path on the server ("Server file"; a relative path is from your home folder; its
  "Browse..." lists the server's folders) and where to save it here ("Save as"; "Browse..." opens the system's Save
  dialog, which asks before replacing a file; empty saves it under its own name in logwerk's working folder).
  "Download" (or Enter in the server file's field) copies it. The bytes go into `<file>.part`, which becomes the
  file only once all of it has come, so a failed or cancelled download never replaces the file you had.
- **Edit file:** a text file of the server (UTF-8, at most 1 MB), edited in the window. "Open" copies it into the
  `edit` folder of your settings folder (`%APPDATA%\logwerk\edit`, `~/.config/logwerk/edit`, for you only) and shows
  it in an editor. "Send back" (or Ctrl+S in the editor) writes your text to that copy and copies it over the
  server's file (OpenSSH's `scp` writes into the file that is there, so it keeps its permissions and owner); its
  line ends (CRLF or LF) and byte order mark are kept, so only what you changed changes. "Reload" copies the server's file again and "Close" stops
  editing and removes the copy; both ask first when your changes have not been sent back. The file is sent back to
  the server it came from, even if the fields have changed since. A file that is not text, or is larger than 1 MB,
  is not opened.
- **Open with:** beside "Close", "Open with..." opens the copy in another editor: one you chose before, Notepad (on
  Windows), the system's own application for the file, or any program ("Choose a program..."). Tick "Make it the
  default" in that menu before choosing, and the button becomes "Open in <editor>", one click; its arrow opens the
  menu again, which can also clear the default. The editors are kept in `editors.conf` in your settings folder.
  What you save in the other editor comes back into logwerk's editor within a second, as a change not sent back yet;
  "Send back" sends it (and takes a save made just before). On Linux a terminal editor such as vi needs a script
  that opens a terminal for it.

Each copy runs on a connection of its own, so an upload, a download, an edit and a command can run at the same time.
A bar shows the bytes copied, the file's size, the percentage and the speed. "Cancel" stops after the piece being
copied (32 KB): an upload leaves an incomplete file on the server; a download saves nothing. The line under it says
how it went: the size and time, or why it failed — in the server's own words when it refused
(`scp: /no/such/folder/app.log: No such file or directory`). It needs `scp` on the server.

**Browsing the server.** The "Browse..." beside a server's path opens a list of the server's folders, read by SFTP
(the server's `sftp` subsystem, as `sftp` uses) on a connection kept open while the list is open. It starts in the
field's folder (or your home folder): double-click a folder to open it, and a file to choose it; "Up", "Home" and
"Refresh" move around, a folder's path can be typed, and "Hidden" shows the names that begin with a dot. For
Upload it chooses a folder: the one chosen in the list, or else the one shown. It lists at most 4096 entries of a
folder. A server without SFTP (some small systems have `scp` but not `sftp-server`) says so, and the path is then
typed as before.

### Debugging with gdb

The tab "Debug over SSH" of "Run a command" debugs a program on another machine: gdbserver runs it there, gdb runs
here with the program's symbols and sources, and they talk through the SSH connection. It has two buttons:
"Run under gdb" (catches a crash and puts every thread's backtrace into the logs) and "Debug..." (the Debugger
window: breakpoints and stepping). The program's own output still comes into the logs, with its levels read by the
format file or guessed, as for any command.

What is needed: `gdbserver` on the server; here, a gdb that can debug the server's processor — `gdb-multiarch`, or
the cross gdb of the toolchain the program was built with (on Windows a Windows build of it, for example the Arm GNU
Toolchain's `aarch64-none-linux-gnu-gdb.exe` or MSYS2's `gdb-multiarch`); the program built with debug information
(`-g`) and that build here; and its sources here, for the Debugger's source view. The SSH server needs no TCP
forwarding: gdbserver talks over the SSH connection's own channel.

The server's fields are at the top, the same as "Over SSH". Then:

- **Program** — its path on the server ("Browse..." lists the server's folders).
- **Folder** — where it runs (empty: your home folder).
- **Arguments** — as the server's shell reads them (gdbserver before version 11 splits one argument that has a space
  in it).
- **gdbserver** — how it is run on the server: `gdbserver`, its path, or `sudo -n gdbserver`.
- **gdb** — how gdb is run here ("Browse..." puts the chosen program's path in, quoted).
- **Symbols** — the program as built here, with its symbols (empty: gdb reads the program from the server; a core
  file needs it).
- **Sysroot** — a folder here with a copy of the server's libraries (its /lib and /usr/lib; empty: gdb reads them
  from the server, which is slower the first time).
- **Commands** — gdb commands, one a line, run once gdb is connected, before the program starts: for example
  `set substitute-path /build/app C:/work/app` when the program was built in another folder, or `monitor ...` for
  gdbserver.

How it works:

1. logwerk runs `cd <folder> && exec <gdbserver> --once - <program> <arguments>` on the server: gdbserver speaks
   gdb's protocol on the command's own standard input and output (the `-`), so **nothing listens on the server**
   — no other user there can reach it. It sends the program's output, and its own lines (marked `[gdbserver]`), to
   its standard error, which logwerk reads as the logs.
2. That output is a pipe, not a terminal, so a C program's `printf` lines would come in blocks: where the server has
   `stdbuf` (GNU coreutils), logwerk runs the program through it (`--wrapper stdbuf -oL --`) so they come line by
   line. Without it (most BusyBox boards), a program that does not flush (`fflush(stdout)`, `setvbuf`, `std::endl`)
   writes in blocks of a few KiB, and its last lines before a crash may not come.
3. logwerk listens on this machine's 127.0.0.1 and carries gdb's connection to gdbserver through the same SSH
   connection: no port is opened to the network and there is no second login. Only gdb's own connection is taken —
   one from another program on this machine is closed at once (Linux: by the process group, through `/proc`;
   Windows: by the job object).
4. gdb starts here and connects there; its lines are marked `[gdb]`. gdb's command file is kept in the `debug`
   folder of your settings folder.

**Run under gdb:** the program runs; only a crash's signals stop it (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT,
SIGSYS) — the others (SIGPIPE, SIGUSR1, timers) reach it as they would without gdb. After a crash, every thread's
backtrace comes into the logs: the signal's line as FATAL, the backtrace as ERROR, gdb's warnings and a nonzero exit
code as WARN, the rest as INFO. gdb then ends, which ends the program. The line under the buttons says how it ended.
Stop ends gdb here and the program on the server.

**Debug...** opens the Debugger window, and the program stops at `main`. It has:

- the buttons Continue (F5), Pause, Next (F10: the next line, over calls), Step (F11: into calls), Finish
  (Shift+F11: until the function returns) and Stop;
- the source where it stopped, read from this machine (the path gdb gives, after `set substitute-path`), with the
  line marked — a click left of a line sets or removes a breakpoint there;
- the tabs **Stack** (a click on a frame shows its variables and its source), **Variables** (name, value and type;
  arguments are marked; a structure shows `{...}`: print it in the console), **Threads** (a click selects one) and
  **Breakpoints** (add one by file and line, turn it on or off, delete it; with its hit count);
- at the bottom gdb's console, where any of gdb's own commands can be typed (`print x`, `x/8x &buf`,
  `info registers`).

Each of these panes (Source, Stack, Variables, Threads, Breakpoints, gdb console) is dockable: it starts in the
Debugger window's own layout, and can be moved within it, dragged into the main window beside the logs, or
floated. The keys act while the Debugger or any of its panes has the focus.

Every stop also comes into the logs as a `[gdb]` line (a crash as FATAL). Stop, or closing the window, ends gdb, then
gdbserver and the program. A breakpoint or Pause stops all of the program's threads, so a real-time program's
watchdogs and timeouts may fire.

**Core files:** give the core file's path on the server in "Core file" ("Browse..." lists the server's folders) and
press "Read core file": it is copied here by SCP (into the `debug` folder of your settings folder, at most 4 GiB) and
read by gdb with Symbols and Sysroot; the signal and every thread's backtrace come into the logs.

### Settings file

`logwerk-gui` reads its settings from the first of these that exists:

1. the file given with `--config=<file>`;
2. `logwerk-gui.conf` in the working directory;
3. your own settings file: `%APPDATA%\logwerk\logwerk-gui.conf` on Windows, `~/.config/logwerk/logwerk-gui.conf` on
   Linux (or `$XDG_CONFIG_HOME/logwerk/`).

Without one it starts as described above. Options given on the command line win over the file. For example:

```
# logwerk-gui.conf
banner-image = logo.png
history      = 20000
local.command = make all
local.run     = yes
ssh.host     = 192.168.1.10
ssh.user     = me
ssh.command  = tail -f /var/log/syslog
ssh.saved-command = tail -f /var/log/syslog
ssh.saved-command = journalctl -f
autosave        = logs/app.txt
autosave.levels = ERROR, WARN
debug.program   = /opt/app/bin/app
debug.gdb       = gdb-multiarch
debug.symbols   = build/arm/app
debug.command   = set substitute-path /build/app /home/me/app
```

| Key | Value |
|---|---|
| `banner`, `banner-image`, `banner-rows` | as the options of the same names (a text file or `none`; a picture; 1-64) |
| `banner-text`, `banner-font`, `banner-spacing`, `banner-ink` | as the options of the same names: a text in big letters and its style |
| `format`, `history` | as the options of the same names |
| `levels` | a levels file, or `none` for the built-in six |
| `local.command` | filled in under "On this machine"; with `local.run = yes` it starts when the window opens |
| `ssh.host`, `ssh.port`, `ssh.user`, `ssh.command` | filled in under "Over SSH"; with `ssh.connect = yes` it connects and runs the command when the window opens |
| `ssh.password` | filled in (hidden) under "Over SSH" |
| `local.saved-command`, `ssh.saved-command` | a command in the list of the Command field of "On this machine" or "Over SSH"; one line each, as many as needed |
| `autosave` | starts Autosave with this file when the window opens (`none`: no autosave) |
| `autosave.every`, `autosave.new-file`, `autosave.levels`, `autosave.levels-only` | as `--autosave-every=N`, `--autosave-new-file`, `--autosave-levels=...`, `--autosave-levels-only` (the two flags take yes/no) |
| `debug.program`, `debug.arguments`, `debug.folder`, `debug.gdbserver` | filled in under "Debug over SSH" (the server's side); with `debug.program`, "Run a command" opens on that tab when no other command is given |
| `debug.gdb`, `debug.symbols`, `debug.sysroot`, `debug.core` | filled in under "Debug over SSH" (`debug.symbols` and `debug.sysroot` are paths of this machine) |
| `debug.command` | a gdb command for the Commands field; one line each, as many as needed (at most 32) |
| `transfer.upload-file`, `transfer.upload-folder` | filled in under "File transfer" > Upload (the file here, the folder on the server) |
| `transfer.download-file`, `transfer.download-to` | filled in under "File transfer" > Download (the server's file, where it is saved here) |
| `transfer.edit-file` | filled in under "File transfer" > Edit file |

- The syntax is the format files': `key = value`, one per line, `#` starts a comment line.
- Yes/no values take `yes`, `no`, `true`, `false`, `on`, `off`, `1` or `0`.
- File names in it are relative to the settings file's own folder (the autosave file too).
- `--autosave=...` on the command line replaces all of the file's `autosave` keys.
- Each key is given once, except `local.saved-command`, `ssh.saved-command` and `debug.command`. For the first two
  the command line's commands come first in the lists, then the file's, then those saved in the window;
  `--debug-command` replaces the file's `debug.command` lines.
- A mistake (an unknown key, a key given twice, a value out of range, `banner` together with `banner-image`) is
  shown in red with its line number, and the whole file is then left unused.

**About `ssh.password`:** a password in a plain file can be read by anything that can read the file. Prefer to
leave it out and tick "Remember password" once (the system's credential store, above). If you do use it:

- The file must be readable by you alone, as OpenSSH requires for keys: on Linux `chmod 600 logwerk-gui.conf`; on
  Windows its access list (Properties > Security) may name only you, SYSTEM and Administrators — a file in your
  `%APPDATA%` is like that already. Otherwise the password is ignored and the window says why.

The GUI is built where its system headers exist. The CMake option `LOGW_BUILD_GUI` is `AUTO` by default, `ON`
requires the GUI and `OFF` never builds it. On Linux it needs:

```bash
sudo apt install libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev libgl-dev
```

Dear ImGui (v1.91.9-docking: the release on its docking branch) and GLFW (3.4) are submodules, `external/imgui`
and `external/glfw`.

Running commands over SSH needs the `external/libssh2` submodule (libssh2 1.11.1, BSD licence) and, on Linux:

```bash
sudo apt install libssl-dev libzstd-dev libjitterentropy3-dev zlib1g-dev
```

(The last three are the static libraries that Ubuntu's static OpenSSL needs, for the static build below; with
`-DLOGW_STATIC=OFF` `libssl-dev` alone is enough.) The CMake option `LOGW_SSH` is `AUTO` by default, `ON`
requires libssh2 and `OFF` builds without SSH; without it the SSH tab says that this build has no SSH.

## Using logwerk in your program

Add taktwerk and logwerk as submodules, taktwerk first:

```cmake
add_subdirectory(external/taktwerk)
set(LOGW_BUILD_CONSOLE ON)  # logw::terminal and the program; without it only logw::core is built
add_subdirectory(external/logwerk)
target_link_libraries(my_app PRIVATE logw::core logw::terminal)
```

logwerk then uses that taktwerk, and its own `external/taktwerk` may stay empty. The same holds for letterwerk: add yours
before logwerk and it is shared. The GUI and the tests are off inside another project unless you ask for them.

If your project uses [hemmwerk](https://github.com/Emre-Balci/hemmwerk) too, include its flags first and set
`LOGW_HEMMWERK` to `ON`: logwerk then takes your `product_flags`, and its own `hemmwerk` folder may stay empty.

```cpp
logw::Logger<4096U> g_log{};                  // the application logs here, from any thread
                                              // static storage: it embeds its queue
g_log.warn("cycle {} overran by {} ns", cycle, ns);   // any thread

logw::Terminal terminal{};
if (takt::is_ok(terminal.open())) {
    const std::array<logw::ViewSource, 1U> sources{{logw::view_source(g_log)}};
    std::atomic<bool> stop{false};
    static_cast<void>(logw::run_view(terminal, logw::ViewOptions{}, sources, stop));  // until 'q'
}
```

- Log calls never block, never allocate and never format, so they are safe on real-time threads. The record is
  formatted later, on the view's thread.
- The format must be a string literal, with `{}` placeholders for the arguments.
- When the queue is full the record is dropped and counted, and the header shows the count.
- `run_view()` takes over the terminal (the alternate screen) until `q` or until `stop` is set, so do not print to
  standard output meanwhile.
- Without a terminal — a pipe, a file, a test runner — `Terminal::open()` returns `kNotSupported`.

### Already using taktwerk's logger

An application that already logs with `takt::Logger` keeps its loggers and only changes the sink of its
draining thread:

```cpp
logw::LineInbox inbox{};                     // init()ed before use
const logw::WallClock clock{logw::WallClock::now()};
logw::TaktBridge bridge{&inbox, &clock};
g_control_log.drain(&logw::takt_sink, &bridge, 64U);   // instead of takt::write_log_line_to_fd
```

`view_source(inbox)` makes a source of the inbox, so you add it to the view's sources next to your own loggers.

## Build
Clone it and fetch its submodules (not `--recursive`: letterwerk's own taktwerk, for example, is not needed):
```bash
git clone https://github.com/Emre-Balci/logwerk.git
cd logwerk
git submodule update --init
git -C external/letterwerk submodule update --init external/stb
```

Linux (GCC 9 or newer, or Clang 10 or newer; CMake 3.21 or newer; Ninja):
```bash
cmake --preset gcc-debug && cmake --build --preset gcc-debug && ctest --preset gcc-debug
./build/gcc-debug/console/logwerk demo
```

`scripts/build-linux-gui.sh` does all of this with the GUI required (`-DLOGW_BUILD_GUI=ON`): it checks the system packages
(`--install-deps` apt-installs the missing ones), checks out missing submodules, then configures, builds and tests a
preset (`gcc-release` by default; `--no-tests`, `--run` to open `logwerk-gui demo` after):
```bash
scripts/build-linux-gui.sh --install-deps gcc-debug
```

Windows (Visual Studio 2022 or newer with "Desktop development with C++"):
```bat
scripts\build-msvc.bat msvc-debug
build\msvc-debug\console\logwerk.exe demo
```

Presets: `gcc-debug`, `gcc-release`, `clang-debug`, `clang-release`, `asan`, `tsan`, `tidy` (Linux);
`gcc-debug-32`, `gcc-release-32` (32-bit x86 Linux, without the GUI and SSH: `g++ -m32`, needs `g++-multilib` and glibc 2.34 or
later); `msvc-debug`, `msvc-release`, `msvc-asan` (Windows). Every build is warning-free (`-Werror`, `/WX`).

What is built depends on what is there: the GUI needs the X11 and OpenGL headers on Linux (`LOGW_BUILD_GUI`), SSH needs
`external/libssh2` and, on Linux, `libssl-dev` (`LOGW_SSH`), and picture banners need `external/letterwerk` with its
`external/stb` (`LOGW_PICTURES`). Each is `AUTO`; `ON` makes it required and `OFF` leaves it out.

On Linux the executables are linked statically (the CMake option `LOGW_STATIC`, `ON` by default), so that a
binary copied to another machine runs without the libraries of the machine that built it:

- `logwerk` and the tests: no shared library at all (`ldd` says "not a dynamic executable"). Built with SSH
  sources, glibc (`libc.so.6`, `libm.so.6`) stays shared and everything else is static: SSH's host name lookup
  (`getaddrinfo()`) needs the system's glibc, which a static glibc only finds when the machine has the same glibc
  version as the one that built it. Any glibc at least as new as the build machine's runs it.
- `logwerk-gui`: the C++ and GCC runtimes are static; glibc, `libGL` (the graphics driver) and the X11 libraries
  that GLFW loads when it starts stay shared, because a graphics driver cannot be linked into a program.
- The `asan` and `tsan` presets link dynamically (the sanitizers' runtimes are shared libraries), and
  `-DLOGW_STATIC=OFF` turns it off. Windows builds are not affected.

## Layout
| Directory | What |
|---|---|
| `core/` | `logw-core`: levels, the producer queue, the log store, layout and frames |
| `console/` | `logw-terminal` and `logwerk`: the terminal front end |
| `gui/` | `logwerk-gui`: the window (Dear ImGui over GLFW and OpenGL 3) |
| `docs/` | `ARCHITECTURE.md`: the threads, the groups, resizing |
| `external/taktwerk` | the foundation library (submodule; never edited here) |
| `external/letterwerk` | picture banners (optional submodule; only its core is built) |
| `external/imgui` | Dear ImGui, the GUI's widgets (third-party submodule; never edited) |
| `external/glfw` | GLFW, the GUI's window and input (third-party submodule; never edited) |
| `external/libssh2` | libssh2, SSH for the GUI's commands (optional third-party submodule; never edited) |
| `hemmwerk`, `gate/`, `fuzz/` | the merge gate (submodule), its settings here, and the fuzz targets |

## The merge gate
Every pull request runs [hemmwerk](https://github.com/Emre-Balci/hemmwerk), a set of strict checks: warnings, clang-tidy,
narrowing, ignored results, recursion, calls on the real-time path, six test builds (four with sanitizers) and fuzzing of
the format, levels, theme, banner and UTF-8 parsers. On Ubuntu 26.04 (WSL is fine):
```bash
bash hemmwerk/checks/install_tools.sh      # once
python3 hemmwerk/checks/run.py             # every check of a merge
python3 hemmwerk/checks/run.py planted     # does every check find its planted faults?
```
`gate/gate.toml` has the settings, and the reason for each check that is off. The gate covers `logw-core`, the library that
applications link. The terminal, the GUI and SSH are built and tested by the CI workflow only.
`gate/baseline.txt` lists the old findings that may stay, functions of the parsers that are too complex; it can only shrink.

## Working on it
[AGENTS.md](../AGENTS.md) has the rules for people and coding agents.

## Licence
MIT: see [LICENSE](../LICENSE). Dear ImGui, GLFW, libssh2 and stb have their own licences, in their folders.
