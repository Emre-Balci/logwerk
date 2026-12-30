#include "commands.hpp"

#include "logw/app/about.hpp"

namespace logw::console {
namespace {

constexpr std::string_view kDemoUsage{
    "[--banner=<file>|none | --banner-text=<text>] [--banner-image=<picture> [--banner-rows=N]\n"
    "       [--banner-layout=right|below|above]] [--levels=<file>|none]\n"
    "       [--level=<min>] [--threads=N] [--rate=N] [--history=N] [--fps=N] [--min-log-rows=N] [--no-color]\n"
    "       [--no-time] [--autosave=<file> [--autosave-every=N] [--autosave-new-file]\n"
    "       [--autosave-levels=<level>,... [--autosave-levels-only]]]\n"
    "       [--snapshot=<columns>x<rows> [--count=N]]\n"
    "       [--search=<text> [--match-case] [--filter]] [--filter-out=<text>]... [--hide-levels=<level>,...]\n"
    "       [--export=<file>]\n"
    "  Several threads log at every level and the screen shows them: the header (banner, and per level its\n"
    "  count and latest record) on top, the live logs below. Resize the terminal to see the layout follow;\n"
    "  q or Ctrl+C quits.\n"
    "  Keys: / search, n N the match before (older) / after, f shows only the lines with it, c match case,\n"
    "  x filter out a word (Tab: anywhere, the message or a column), X shows its lines again, 1-9 hide or show\n"
    "  a level (0: all), e export the lines shown, Up Down PgUp PgDn Home End scroll back (End follows again),\n"
    "  Esc clears the search, ? lists the keys, q quits.\n"
    "  --banner     an ASCII-art text file for the header, or none (default: the built-in banner)\n"
    "  --banner-image  a picture (PNG, JPEG, GIF, BMP, PNM) drawn as ASCII art at the header's size, again\n"
    "               after every resize (needs a build with letterwerk); --banner-rows: its most rows, 1-64 (8).\n"
    "               With --banner or --banner-text the text goes with it: --banner-layout=right (default),\n"
    "               below or above the picture\n"
    "  --banner-text   a text drawn in big letters, like the built-in banner (\\n starts a new line);\n"
    "               --banner-font: logwerk (default), block, big or a FIGlet font file; --banner-spacing:\n"
    "               columns between letters, 0-8 (1); --banner-ink: the character of big's dots (#)\n"
    "  --levels     a levels file: your own levels, and the built-in ones you keep (default:\n"
    "               logwerk-levels.conf in the working directory, when there is one; none: the built-in six).\n"
    "               One record in 8 is then of one of your levels\n"
    "  --level      the lowest level logged, by the levels' order: trace, debug, info, warn, error, fatal or\n"
    "               one of yours (default: the lowest)\n"
    "  --threads    producer threads, 1-16 (default 3); --rate: records per second per thread (default 20)\n"
    "  --history    log lines kept for scrolling into view on a resize (default 10000)\n"
    "  --fps        most redraws per second, 1-120 (default 30)\n"
    "  --no-color   no colours (also when NO_COLOR is set); --no-time: log lines without their time\n"
    "  --autosave   save every line to a file as it comes, each time --autosave-every=N lines (1000) have\n"
    "               gathered: appended to it, or with --autosave-new-file in a new numbered file each time\n"
    "               (app-0001.txt, ...). --autosave-levels=ERROR,WARN gives those levels a file of their own\n"
    "               too (app.ERROR.txt), --autosave-levels-only leaves out the main file. A .csv name saves\n"
    "               CSV, any other text. The line under the header shows what was saved, and the rest is\n"
    "               written when it quits\n"
    "  --snapshot   print one screen of that size as plain text after --count records (default 50), no\n"
    "               terminal needed\n"
    "  --search     a text to find: marked in the lines, its newest match shown in the middle; --match-case;\n"
    "               --filter shows only the lines with it\n"
    "  --filter-out hides the lines with this text, anywhere in them (may be given up to 64 times)\n"
    "  --hide-levels  levels not shown, e.g. trace,debug (the keys 1-9 show them again)\n"
    "  --export     when it ends, write the lines shown to this file (.csv: CSV, else text); with --snapshot,\n"
    "               after the screen"};

constexpr std::string_view kTailUsage{
    "<file | -> [--format=<file>|none] [--levels=<file>|none]\n"
    "       [--banner=<file>|none | --banner-text=<text>] [--banner-image=<picture> [--banner-rows=N]\n"
    "       [--banner-layout=right|below|above]]\n"
    "       [--history=N] [--fps=N] [--min-log-rows=N] [--max-line=N] [--no-color] [--no-time]\n"
    "       [--autosave=<file> [--autosave-every=N] [--autosave-new-file]\n"
    "       [--autosave-levels=<level>,... [--autosave-levels-only]]]\n"
    "       [--snapshot=<columns>x<rows>]\n"
    "       [--search=<text> [--match-case] [--filter]] [--filter-out=<text>]... [--hide-levels=<level>,...]\n"
    "       [--export=<file>]\n"
    "  Shows another program's log lines with the header on top: a log file, followed as it grows (and\n"
    "  read again from the start when it is truncated), or standard input with - :\n"
    "      my-program 2>&1 | logwerk tail -\n"
    "  q or Ctrl+C quits.\n"
    "  Keys: / search, n N the match before (older) / after, f shows only the lines with it, c match case,\n"
    "  x filter out a word (Tab: anywhere, the message or a column), X shows its lines again, 1-9 hide or show\n"
    "  a level (0: all), e export the lines shown, Up Down PgUp PgDn Home End scroll back (End follows again),\n"
    "  Esc clears the search, ? lists the keys, q quits.\n"
    "  Each line's level is guessed from a level word near its start (WARN, error, [E], ...; INFO when there\n"
    "  is none), unless a format file describes the lines; lines that no pattern matches are still guessed.\n"
    "  --format     a format file, or none to guess every line (default: logwerk-format.conf in the working\n"
    "               directory, when there is one). For example:\n"
    "                   format = {time} [{level}] {message}\n"
    "                   format = {level}: {skip} - {message}\n"
    "                   format = {time} [{object} {level}] {message}\n"
    "                   level.WARN = W, WRN\n"
    "               {time} and {skip} are matched and ignored; the shown time is when the line was read.\n"
    "               Any other name, such as {object} or {thread}, is shown as a column between the level\n"
    "               and the message (letters, digits, _ - . ; at most 8 columns)\n"
    "  --levels     a levels file (default: logwerk-levels.conf in the working directory, when there is one):\n"
    "                   level = DEBUG          # lowest to highest; a built-in level not listed is removed\n"
    "                   level = INFO\n"
    "                   level = NOTICE         # a level of your own\n"
    "                   level = ERROR\n"
    "                   words.NOTICE = note    # more words that find it in a line\n"
    "                   terminal.NOTICE = bright-cyan\n"
    "               Lines of a removed level are hidden (removed = default shows them at the default level)\n"
    "  --banner     an ASCII-art text file for the header, or none (default: the built-in banner)\n"
    "  --banner-image  a picture drawn as ASCII art at the header's size (needs a build with letterwerk);\n"
    "               --banner-rows: its most rows, 1-64 (8). With --banner or --banner-text the text goes\n"
    "               with it: --banner-layout=right (default), below or above the picture\n"
    "  --banner-text   a text drawn in big letters, like the built-in banner (\\n starts a new line);\n"
    "               --banner-font: logwerk (default), block, big or a FIGlet font file; --banner-spacing:\n"
    "               columns between letters, 0-8 (1); --banner-ink: the character of big's dots (#)\n"
    "  --history   log lines kept for scrolling into view on a resize (default 10000)\n"
    "  --max-line   longest line kept in bytes, 16-8192 (default 1024); longer lines are cut\n"
    "  --fps        most redraws per second, 1-120 (default 30)\n"
    "  --no-color   no colours (also when NO_COLOR is set); --no-time: log lines without their time\n"
    "  --autosave   save every line to a file as it comes, each time --autosave-every=N lines (1000) have\n"
    "               gathered: appended to it, or with --autosave-new-file in a new numbered file each time\n"
    "               (app-0001.txt, ...). --autosave-levels=ERROR,WARN gives those levels a file of their own\n"
    "               too (app.ERROR.txt), --autosave-levels-only leaves out the main file. A .csv name saves\n"
    "               CSV, any other text. The line under the header shows what was saved, and the rest is\n"
    "               written when it quits\n"
    "  --snapshot   read the whole input, then print one screen of that size as plain text (no terminal);\n"
    "               with --autosave it saves the whole input: logwerk tail app.log --snapshot=80x24\n"
    "               --autosave=app.csv\n"
    "  --search     a text to find: marked in the lines, its newest match shown in the middle; --match-case;\n"
    "               --filter shows only the lines with it\n"
    "  --filter-out hides the lines with this text, anywhere in them (may be given up to 64 times)\n"
    "  --hide-levels  levels not shown, e.g. trace,debug (the keys 1-9 show them again)\n"
    "  --export     when it ends, write the lines shown to this file (.csv: CSV, else text); with --snapshot,\n"
    "               after the screen"};

}  // namespace

takt::Status add_commands(takt::CommandRegistry& registry) noexcept {
    takt::Status status{
        registry.add("version", "Prints the version", "",
                     [](const takt::CommandArguments& /*arguments*/, const takt::CommandOutput& out) noexcept {
                         out.line(version());
                         return takt::Status::kOk;
                     })};
    if (takt::is_ok(status)) {
        status = registry.add("demo", "Shows the log view with generated records", kDemoUsage,
                              [](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
                                  return run_demo(arguments, out);
                              });
    }
    if (takt::is_ok(status)) {
        status = registry.add("tail", "Shows a log file, or standard input, as it grows", kTailUsage,
                              [](const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept {
                                  return run_tail(arguments, out);
                              });
    }
    return status;
}

}  // namespace logw::console
