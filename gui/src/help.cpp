/// @file help.cpp
/// @brief logwerk-gui's Help window: see help.hpp. The text follows README.md; keep the two in step.

#include "help.hpp"

#include <array>
#include <cstddef>
#include <string_view>

#include "imgui.h"
#include "logw/view/theme.hpp"
#include "look.hpp"

namespace logw::gui {
namespace {

/// A paragraph, wrapped at the window's width.
void paragraph(const std::string_view text) noexcept {
    ImGui::PushTextWrapPos(0.0F);
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::PopTextWrapPos();
}

/// A bulleted item, wrapped.
void item(const std::string_view text) noexcept {
    ImGui::Bullet();
    paragraph(text);
}

/// Text in a monospace box, as typed (a command line, a settings file).
void example(const std::string_view text) noexcept {
    ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kDebug));
    ImGui::Indent();
    ImGui::TextUnformatted(text.data(), text.data() + text.size());
    ImGui::Unindent();
    ImGui::PopStyleColor();
}

/// A table of two columns: a name and what it does.
void table(const char* const id, const std::string_view* const rows, const std::size_t count) noexcept {
    constexpr ImGuiTableFlags kFlags{ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp};
    if (ImGui::BeginTable(id, 2, kFlags)) {
        ImGui::TableSetupColumn("what", ImGuiTableColumnFlags_WidthStretch, 1.0F);
        ImGui::TableSetupColumn("does", ImGuiTableColumnFlags_WidthStretch, 2.2F);
        for (std::size_t i{0U}; (i + 1U) < count; i += 2U) {
            ImGui::TableNextRow();
            static_cast<void>(ImGui::TableNextColumn());
            ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kDebug));
            paragraph(rows[i]);
            ImGui::PopStyleColor();
            static_cast<void>(ImGui::TableNextColumn());
            paragraph(rows[i + 1U]);
        }
        ImGui::EndTable();
    }
}

void section_window() noexcept {
    paragraph(
        "The window has two parts. The header stays on top: the banner, and one row per level (TRACE, DEBUG, "
        "INFO, WARN, ERROR, FATAL) with how many lines of it came, the time of the latest and its message. "
        "Below it are \"Run a command\", the toolbar and the logs, newest at the bottom.");
    item(
        "Every section is dockable. Its tab bar is hidden at first: the small triangle in its top-left corner shows "
        "it. Drag the triangle or the tab to put the section beside or under another, onto another as a tab, or out "
        "as a floating window; drag the line between two to share the room. The places are kept for the next start "
        "(layout.ini in your settings folder); Settings > Look > Reset layout puts them back.");
    item(
        "The Header, Run a command and the toolbar are as tall as their content, so they leave no empty space: Run a "
        "command follows its tab and its list of commands, the toolbar its rows. The logs get the rest. The line "
        "under such a section cannot be dragged; when its content needs more than its share of the window (Header "
        "45%, Run a command 40%, toolbar 30%) it scrolls, and then its edge can be dragged. Floating, it is as tall "
        "as its content; beside the logs, it has their height.");
    item(
        "The arrow at the top right of the Header, Run a command and the toolbar collapses it to its title row (the "
        "Header keeps its counts there); the others take its room. Click the arrow or the title to open it again. "
        "The Header and the toolbar open at every start; Run a command stays as you left it (layout.ini). Reset "
        "layout opens them all. Floating windows collapse by their title bar's arrow.");
    item(
        "Resize the window freely: the banner sits beside the level rows when the Header has room, above them when "
        "it is narrow (the Header grows for it), and is hidden when the Header cannot be that tall. The toolbar "
        "wraps onto more lines.");
    item(
        "Where the lines come from: logwerk-gui demo (made-up lines, to try the window), logwerk-gui tail <file> "
        "(a log file, followed as it grows), my-program 2>&1 | logwerk-gui tail - (another program's output), or "
        "the commands you run from \"Run a command\". With no command the window starts empty.");
    item(
        "Several sources at once: the one it started with (demo, tail) and every command you run (up to 16) each keep "
        "their own lines. The Logs section, All, shows them together; once there are two sources each also gets a "
        "logs window of its own (a tab beside All at first, with its state and counts on top). The header and the "
        "toolbar follow the source whose logs window you used last, or the one chosen in the toolbar's Source list: "
        "its counts, its filter, its Clear, Export and Autosave. A window's X closes it; Show opens it again. In All, "
        "hovering a line shows which source it came from.");
    item(
        "Right-click a line of the logs to copy it (its time, level, columns and message, as Export writes it) or "
        "only its message.");
    item(
        "Help opens with F1 (and --help at start), Settings with Ctrl+, (--settings), About with the button at the "
        "top of Help (--about); on Windows the icon at the left of the window's title bar opens a menu with all "
        "three (the window's own menu stays on a right click on the title bar, or Alt+Space, and has them too).");
}

void section_toolbar() noexcept {
    constexpr std::array<std::string_view, 22U> kRows{{
        "Source list",
        "With two sources or more: which one the header and the toolbar show (All, or one source).",
        "TRACE ... FATAL boxes",
        "Show or hide the lines of a level.",
        "search",
        "Find text in the lines (the message and the columns): every line that has it is tinted and the "
        "text marked; the current match is outlined and shown. Nothing is hidden. Letters match in any case "
        "unless Match case is ticked.",
        "Up and down arrows",
        "The match before (older; Shift+Enter in the search) and the next one (newer; Enter). "
        "Beside them, which match is current and how many there are: 3/17.",
        "Filter",
        "Show only the lines that contain the search (lit while it does); click it again to show every line.",
        "Filter out",
        "Hide the lines that contain words you add in its dialog, each looked for anywhere, in the "
        "message, or in one column (of a format file), in any case or matching it. Lit while there are "
        "any; Remove takes one out.",
        "Follow",
        "Keep the newest line in view. Scrolling up turns it off; ticking it jumps back to the end.",
        "Clear",
        "Empty the logs and the counts of the source shown (All: All only).",
        "Export...",
        "Save the lines shown (the boxes, Filter and Filter out choose them) as .txt or .csv; Browse "
        "opens the system's Save dialog.",
        "Autosave",
        "Save every line that arrives (whatever is shown) to a file each time N lines have come: appended "
        "to one file, or a new numbered file each time; ticked levels get a file of their own too "
        "(app.ERROR.txt). Click it again to stop: what has gathered is written first, as on closing.",
        "N of M lines",
        "How many lines are shown, how many are held (--history), and how many were dropped.",
    }};
    table("toolbar", kRows.data(), kRows.size());
    paragraph(
        "The .txt has one line each, as the logs show them with the date: 2026-11-25 14:03:21.123 WARN  text. "
        "The .csv has a time,level,message header, quoted messages and a UTF-8 mark for spreadsheets; a "
        "message starting with = + - or @ gets a ' in front so that it is not run as a formula.");
}

void section_commands() noexcept {
    paragraph(
        "Each Run or Connect and run starts a new source, also while others run (up to 16 commands); their output "
        "and errors become log lines, read by your format file (below) or with the level guessed. Under the field "
        "each command has a line: its state, Show (its logs window), Stop, and once ended Run again (this "
        "machine) and Remove (its lines stay in All).");
    ImGui::SeparatorText("Profiles");
    item(
        "The row over the tabs saves every field of the four tabs together under a name (Save as...) and loads them "
        "back: choose a profile in its list. Save writes the fields into the current profile again; Remove deletes "
        "it. --profile=<name> loads one at start.");
    item(
        "The password is never saved in a profile, and loading one clears the Password field: Remember password "
        "keeps it in the system's store. Profiles are files <name>.conf in the profiles folder of your settings "
        "folder.");
    item(
        "Export settings... saves every setting in one file to take to another machine (the settings file without "
        "its password, the profiles, saved commands, editors, levels, format, look, theme files and layout; you tick "
        "which). Import settings... on the other machine shows what each part would replace and writes the ones you "
        "tick. Passwords never travel. Only import settings from someone you trust: they name commands logwerk runs.");
    ImGui::SeparatorText("On this machine");
    item(
        "Browse... picks a program with the system's Open dialog; its path goes into the field (quoted where needed, a "
        ".ps1 script run by PowerShell), and you add its arguments after it.");
    item(
        "Type a command and press Run or Enter. It runs in the system's shell (cmd.exe on Windows, /bin/sh "
        "elsewhere), so pipes and && work. Stop ends it and what it started; its line shows the exit code.");
    item(
        "The button right of each Command field lists the saved commands of that tab: choose one to put it into the "
        "field. Save adds the field's command (kept in commands.conf in your settings folder), Remove takes a saved "
        "one out. Commands from --local-saved-command / --ssh-saved-command and the settings file's "
        "local.saved-command / ssh.saved-command are listed first.");
    ImGui::SeparatorText("Over SSH");
    item(
        "Host (a name or an IP address), port, user, password and command, then \"Connect and run\". The command "
        "runs in a terminal on the server (as ssh -t), so its lines arrive as they are written.");
    item(
        "The first time, the server's key fingerprint (SHA256:...) is shown: compare it with the server's own "
        "(ssh-keygen -lf on its host key file), then Trust and remember (added to ~/.ssh/known_hosts), Trust once, "
        "or Cancel. A server whose key has changed is refused.");
    item(
        "Remember password keeps it in the system's credential store (Windows' Credential Manager; on Linux the "
        "keyring through secret-tool), only after a successful login. Leave the field empty next time to use it; "
        "Forget removes it. With no password at all, the keys of a running ssh-agent are tried.");
    item(
        "Stop ends an SSH command on the server first (TERM, then KILL a second later, then it hangs up the "
        "command's terminal), still showing what it writes, and then closes the connection.");
    item("On Windows a server with only an Ed25519 host key cannot be used (ECDSA and RSA work).");
    ImGui::SeparatorText("File transfer");
    item(
        "A tab of Run a command, beside Over SSH: it copies files by SCP with the server's fields at its top (the "
        "same as Over SSH's), on connections of their own, so copies and a command can run at once.");
    item(
        "Upload: a file of this machine (Browse...) and a folder on the server (empty: your home folder); a file of "
        "that name there is replaced. Download: the file's path on the server and where to save it here (Browse... "
        "opens the Save dialog; empty: its own name in logwerk's working folder); it is saved as <file>.part and "
        "renamed only when complete, so a failed download never replaces your file.");
    item(
        "Edit file: a text file of the server (UTF-8, at most 1 MB). Open copies it to the edit folder of your "
        "settings folder and shows it in an editor; Send back (or Ctrl+S in the editor) writes your text to that copy "
        "and copies it over the server's file, which keeps its permissions. Its line ends (CRLF or LF) are kept. "
        "Reload copies the server's file again; Close removes the copy here. Both ask first when your changes "
        "have not been sent back.");
    item(
        "Open with (beside Close): opens the copy in another editor: one chosen before, Notepad on Windows, the "
        "system's own app for the file, or any program (Choose a program...). Tick Make it the default first, and "
        "the button becomes Open in <editor>; its arrow opens the menu again (Clear the default too). What you save "
        "there comes back into the editor here within a second; Send back sends it.");
    item(
        "Browse... beside a server's path lists the server's folders, by SFTP, when the server has it: double-click "
        "a folder to open it, a file to choose it (Upload chooses a folder). Up, Home and Refresh move around; "
        "Hidden shows the names that begin with a dot. A server without SFTP says so: type the path instead.");
    item(
        "A bar shows the bytes copied, the file's size and the speed. Cancel stops it: an upload leaves an "
        "incomplete file on the server, a download saves nothing. The line under it says how it went, or the "
        "server's own words (e.g. No such file or directory) when it refused.");
    ImGui::SeparatorText("Debug over SSH (gdb)");
    item(
        "gdbserver runs the program on the server (Program, Folder, Arguments; gdbserver says how to run it "
        "there) and gdb runs here (gdb: gdb-multiarch, or your toolchain's cross gdb), joined through this SSH "
        "connection: no port is opened to the network. The program's lines come into the logs as a command's; "
        "gdbserver's are marked [gdbserver] and gdb's [gdb].");
    item(
        "Symbols is the program as built here, with debug information (empty: gdb reads it from the server). "
        "Sysroot is a copy of the server's libraries here (empty: read from the server, slower). Commands are gdb "
        "commands, one a line, run once connected: set substitute-path /build/dir C:/my/src finds the sources "
        "where you keep them.");
    item(
        "Run under gdb: the program runs until it ends or crashes (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, "
        "SIGSYS stop it; other signals pass); a crash's signal comes as FATAL and every thread's backtrace as "
        "ERROR. Stop ends gdb and the program.");
    item(
        "Debug...: the Debugger window, stopped at main. Continue (F5), Pause, Next (F10), Step (F11), Finish "
        "(Shift+F11), Stop; the source with the current line (a click left of a line sets or removes a "
        "breakpoint); the stack, variables, threads and breakpoints; gdb's console takes its own commands "
        "(print x). Each pane docks like the main window's sections. Closing the Debugger ends the run.");
    item(
        "Read core file copies the core file from the server (at most 4 GiB) and shows its signal and backtraces "
        "in the logs; it needs Symbols.");
    item(
        "The server needs gdbserver; it talks over the SSH connection itself (nothing listens there). Where the "
        "server has stdbuf the program's output comes line by line; without it, a program that does not flush "
        "writes in blocks.");
}

void section_look() noexcept {
    paragraph(
        "Settings (Ctrl+, or the title bar's icon on Windows) changes the look, as Notepad++'s Style "
        "Configurator does:");
    item(
        "Theme: Dark (the default), Light, Black, Midnight, Paper, Forest or High contrast, or your own theme files "
        "(*.theme in the themes folder of your settings folder; Reload theme files lists new ones).");
    item(
        "Colours: the background, text, dim text, fields, accent, borders and each level's colour; changes show at "
        "once. Reset goes back to the theme's own colours.");
    item(
        "Font: the system's monospace fonts (Consolas, Cascadia Mono, DejaVu Sans Mono, ...), or any .ttf/.otf file, "
        "and its size.");
    item(
        "Save keeps the look for every start (appearance.conf in your settings folder: %APPDATA%\\logwerk, "
        "~/.config/logwerk). Save as theme writes the colours as <name>.theme in the themes folder, to share or keep. "
        "Undo changes goes back to the saved look.");
    paragraph(
        "A theme file has the settings file's syntax: name = ..., color.background = #RRGGBB, ... (color. "
        "background, text, dim, frame, accent, border, trace, debug, info, warn, error, fatal); it needs only "
        "the colours it changes from the built-in theme its name names.");
}

void section_levels() noexcept {
    paragraph(
        "The levels are yours to choose: keep the built-in ones you need, remove the others, and add your own "
        "(16 in all). Settings > Levels edits them: the order (lowest first: the header's rows and the "
        "filters follow it), a colour, more words that find a level in a line, and whether its lines stand "
        "out as ERROR's do. Apply uses them at once; Apply and save keeps them for every start.");
    paragraph("They are kept in a levels file, which you can also write yourself:");
    example(
        "# logwerk-levels.conf: lowest to highest\n"
        "level = DEBUG\n"
        "level = INFO\n"
        "level = NOTICE\n"
        "level = WARN\n"
        "level = ERROR\n"
        "level = AUDIT\n"
        "words.NOTICE    = note, ntc\n"
        "color.NOTICE    = #4FC1E9\n"
        "terminal.NOTICE = bright-cyan\n"
        "emphasis.AUDIT  = yes\n"
        "default         = INFO\n"
        "removed         = hide");
    item(
        "A built-in level not listed (TRACE and FATAL above) is removed: its lines are hidden, or shown at the "
        "default level with removed = default.");
    item(
        "default is the level of a line whose level is not found. color. is the colour here (else the theme's, or "
        "a palette's for your levels); terminal. is logwerk's (a colour, \"on\" a colour, bold, dim).");
    item(
        "logwerk-gui reads --levels=<file>, the settings file's levels key, else the file Settings saves "
        "(logwerk-levels.conf in your settings folder), else logwerk-levels.conf in the working directory. "
        "logwerk reads --levels=<file>, else logwerk-levels.conf in the working directory.");
    item(
        "--level=<lowest> follows the order (--level=notice). A program of yours logs its own level with "
        "log.log(logw::custom_level(0), ...): the first new level of the file, then custom_level(1), ...");
}

void section_settings() noexcept {
    paragraph(
        "logwerk-gui reads its settings from the first of: --config=<file>; logwerk-gui.conf in the working "
        "directory; %APPDATA%\\logwerk\\logwerk-gui.conf on Windows, ~/.config/logwerk/logwerk-gui.conf on Linux. "
        "Without one it starts as it is. Options on the command line win over the file. One key = value a "
        "line; a line starting with # is a comment; file names are relative to the settings file.");
    example(
        "# logwerk-gui.conf\n"
        "banner-text   = MY SERVICE\n"
        "history       = 20000\n"
        "format        = my-format.conf\n"
        "levels        = my-levels.conf\n"
        "local.command = make all\n"
        "local.run     = no\n"
        "ssh.host      = 192.168.1.10\n"
        "ssh.port      = 22\n"
        "ssh.user      = me\n"
        "ssh.command   = tail -f /var/log/syslog\n"
        "ssh.connect   = no\n"
        "autosave        = logs/app.txt\n"
        "autosave.levels = ERROR, WARN");
    constexpr std::array<std::string_view, 32U> kRows{{
        "banner",
        "An ASCII-art text file for the header, or none.",
        "banner-image",
        "A picture (PNG, JPEG, GIF, BMP, PNM), shown as itself, scaled to the header. With banner or "
        "banner-text, that text is drawn with it.",
        "banner-layout",
        "Where that text goes: right of the picture (the default), below or above it.",
        "banner-text",
        "A text in big letters, in the style of the built-in LOGWERK banner (\\n: a second line).",
        "banner-font",
        "logwerk (that style), block or big (letterwerk's 5 x 7 font), or a FIGlet font file (.flf).",
        "banner-spacing, banner-ink",
        "Columns between letters (0-8), and the character of big's dots.",
        "format, history",
        "A format file (or none); how many log lines are kept.",
        "levels",
        "A levels file (or none: the built-in six).",
        "local.command, local.run",
        "The command of \"On this machine\"; yes starts it when the window opens.",
        "ssh.host, ssh.port, ssh.user",
        "The fields of \"Over SSH\".",
        "ssh.password",
        "Filled in hidden. Only from a file that only you can read (Linux: chmod 600; Windows: no "
        "other user or group in its access list); "
        "Remember password is the safer way.",
        "ssh.command, ssh.connect",
        "The command run over SSH; yes connects and runs it when the window opens.",
        "local.saved-command, ssh.saved-command",
        "A command in the list of each Command field; one line each, as many "
        "as needed.",
        "autosave",
        "Start Autosave with this file when the window opens (none: no autosave).",
        "autosave.every, autosave.new-file, autosave.levels, autosave.levels-only",
        "As the --autosave-... options: N; yes for a new file every N lines; the levels with a file of their own; "
        "yes for the level files only.",
        "transfer.upload-file, transfer.upload-folder, transfer.download-file, transfer.download-to, "
        "transfer.edit-file",
        "The fields of File transfer: Upload's file and folder, Download's file and where it goes, Edit file's file.",
    }};
    table("settings", kRows.data(), kRows.size());
    paragraph(
        "A mistake (an unknown key, a key twice, a value out of range, banner with banner-text) is shown in red "
        "at the top with its line number, and the file is not used.");
}

void section_formats() noexcept {
    paragraph(
        "Without a format file, each line's level is guessed from a word near its start (trace, debug, info, "
        "warn, warning, error, err, fatal, critical in any case, or [E], [W] ...); a line without one is INFO. "
        "A format file describes your lines instead; lines it does not match are still guessed.");
    example(
        "# logwerk-format.conf\n"
        "format = {time} [{level}] {message}\n"
        "format = {level}: {skip} - {message}\n"
        "format = {time} [{object} {level}] {message}\n"
        "level.WARN  = W, WRN\n"
        "level.ERROR = E, ERR, FAIL");
    item(
        "Patterns are tried in order. {time} and {skip} are matched and ignored, {level} is the level word, "
        "{message} the message (the whole line when a pattern has none); {{ and }} are braces.");
    item(
        "Any other name, such as {object} or {thread}, is a column: shown between the level and the message, as "
        "wide as its widest value (at most 32 characters), searched and exported with the line. Names are letters, "
        "digits, _ - and .; at most 8 columns.");
    item(
        "Give it with --format=<file> or the format key; else logwerk-format.conf in the working directory, else the "
        "one Settings > Format saved in your settings folder, is used "
        "when it is there; --format=none always guesses.");
    item(
        "Settings > Format edits the format file in use (with none, it creates logwerk-format.conf in your settings "
        "folder): it checks the text as you type and shows how a line you paste is read. Apply uses it for the "
        "commands started from then on; Apply and save also writes the file; --settings=format opens the page.");
}

void section_options() noexcept {
    constexpr std::array<std::string_view, 40U> kRows{{
        "logwerk-gui",
        "An empty window; run commands from it.",
        "logwerk-gui demo",
        "Made-up lines at every level: --threads=N, --rate=N, --level=<lowest>.",
        "--levels=<file>|none",
        "A levels file: your levels, and the built-in ones you keep.",
        "logwerk-gui tail <file | ->",
        "A log file or standard input: --format=<file>|none, --max-line=N.",
        "--run=<command>",
        "Start a command on this machine when the window opens; give it again for more.",
        "--collapse=header,run,toolbar",
        "Collapse these sections to their title at start (their arrows open them).",
        "--profile=<name>",
        "Load that profile into the fields of Run a command at start.",
        "--config=<file>",
        "The settings file.",
        "--banner=..., --banner-image=..., --banner-text=...",
        "As the settings keys of the same names; also "
        "--banner-font, --banner-spacing, --banner-ink, "
        "--banner-rows, --banner-layout.",
        "--history=N",
        "Log lines kept (10000).",
        "--ssh-host=..., --ssh-port=N, --ssh-user=..., --ssh-password=..., --ssh-command=..., --ssh-connect",
        "Fill in \"Over SSH\", as the ssh.* settings; --ssh-connect connects at start. A password on the command "
        "line can be seen by others in the list of processes while logwerk starts: prefer \"Remember password\".",
        "--debug-program=..., --debug-gdb=..., --debug-symbols=..., ...",
        "Fill in \"Debug over SSH\", as the debug.* settings (also --debug-arguments, --debug-folder, "
        "--debug-gdbserver, --debug-sysroot, --debug-core; --debug-command as often as needed).",
        "--export=<file.txt|file.csv>",
        "Save the shown lines when the window closes.",
        "--local-saved-command=..., --ssh-saved-command=...",
        "Commands in the Command fields' lists, as many as "
        "given (as the settings keys of the same names).",
        "--autosave=<file>|none",
        "Start Autosave: --autosave-every=N, --autosave-new-file, "
        "--autosave-levels=ERROR,WARN, --autosave-levels-only (none: not even from the "
        "settings file). logwerk demo and tail take them too.",
        "--screenshot=<file.bmp>",
        "Draw --frames=N frames (30) at --window-size=WxH, save the window, exit.",
        "logwerk",
        "The same in a terminal: logwerk demo, logwerk tail; logwerk help.",
        "Your own program",
        "Link logw::core and logw::terminal: log from any thread, real-time ones too "
        "(README.md, \"Using logwerk in your program\").",
        "taktwerk's logger",
        "Its lines can be shown too, through logw::takt_sink (README.md).",
        "README.md",
        "Everything above, in full.",
    }};
    table("options", kRows.data(), kRows.size());
}

}  // namespace

bool draw_help(bool& open) noexcept {
    if (!open) {
        return false;
    }
    const ImGuiViewport* const viewport{ImGui::GetMainViewport()};
    const ImVec2 size{viewport->WorkSize.x * 0.8F, viewport->WorkSize.y * 0.85F};
    ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2{viewport->WorkPos.x + (viewport->WorkSize.x * 0.5F),
                                   viewport->WorkPos.y + (viewport->WorkSize.y * 0.5F)},
                            ImGuiCond_Appearing, ImVec2{0.5F, 0.5F});
    ImGui::SetNextWindowBgAlpha(1.0F);  // Opaque: the logs moving behind it would make it hard to read.
    bool about{false};
    const bool shown{ImGui::Begin("logwerk - Help", &open, ImGuiWindowFlags_NoSavedSettings)};
    decorate_title_bar();
    if (shown) {
        about = ImGui::Button("About logwerk");
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, theme_color(ThemeColor::kDim));
        paragraph("Its version, licence, the libraries it is made with, and this build's details.");
        ImGui::PopStyleColor();
        if (ImGui::CollapsingHeader("The window", ImGuiTreeNodeFlags_DefaultOpen)) {
            section_window();
        }
        if (ImGui::CollapsingHeader("The toolbar and exporting", ImGuiTreeNodeFlags_DefaultOpen)) {
            section_toolbar();
        }
        if (ImGui::CollapsingHeader("Running commands: on this machine, over SSH, and debugging")) {
            section_commands();
        }
        if (ImGui::CollapsingHeader("Settings: themes and fonts")) {
            section_look();
        }
        if (ImGui::CollapsingHeader("Levels: your own, and the ones you keep")) {
            section_levels();
        }
        if (ImGui::CollapsingHeader("Customising: the settings file and the banner")) {
            section_settings();
        }
        if (ImGui::CollapsingHeader("Format files: reading the levels of your lines")) {
            section_formats();
        }
        if (ImGui::CollapsingHeader("Starting it: commands and options")) {
            section_options();
        }
    }
    ImGui::End();
    return about;
}

}  // namespace logw::gui
