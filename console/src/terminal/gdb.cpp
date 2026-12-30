// gdb.hpp: what logwerk tells gdbserver and gdb, and what their lines mean. Text only, no I/O.
#include "logw/terminal/gdb.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace logw {
namespace {

/// The start of gdbserver_command(): $w becomes gdbserver's wrapper `stdbuf -oL` when the server has stdbuf
/// (coreutils), and stays empty otherwise (BusyBox), so that the command runs either way.
constexpr std::string_view kStdbufWrapperTest{"w=; command -v stdbuf >/dev/null 2>&1 && w='--wrapper stdbuf -oL --'; "};

constexpr bool is_plain_space(const char character) noexcept {
    return character == ' ';
}

constexpr bool is_decimal_digit(const char character) noexcept {
    return (character >= '0') && (character <= '9');
}

[[nodiscard]] bool begins_with(const std::string_view text, const std::string_view prefix) noexcept {
    return (prefix.size() <= text.size()) && (text.substr(0U, prefix.size()) == prefix);
}

[[nodiscard]] bool ends_with(const std::string_view text, const std::string_view suffix) noexcept {
    return (suffix.size() <= text.size()) && (text.substr(text.size() - suffix.size()) == suffix);
}

[[nodiscard]] bool contains(const std::string_view text, const std::string_view part) noexcept {
    return text.find(part) != std::string_view::npos;
}

/// The number of decimal digits at @p text from @p begin onwards; bounded by the text's length.
[[nodiscard]] std::size_t digit_run(const std::string_view text, const std::size_t begin) noexcept {
    std::size_t count{0U};
    while (((begin + count) < text.size()) && is_decimal_digit(text[begin + count])) {
        ++count;
    }
    return count;
}

/// @p text without spaces at both ends.
[[nodiscard]] std::string_view trim_spaces(std::string_view text) noexcept {
    std::size_t begin{0U};
    while ((begin < text.size()) && is_plain_space(text[begin])) {
        ++begin;
    }
    std::size_t end{text.size()};
    while ((end > begin) && is_plain_space(text[end - 1U])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

/// Whether @p text is empty or only spaces.
[[nodiscard]] bool only_spaces(const std::string_view text) noexcept {
    for (const char character : text) {
        if (!is_plain_space(character)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool has_line_break_or_nul(const std::string_view text) noexcept {
    for (const char character : text) {
        if ((character == '\0') || (character == '\r') || (character == '\n')) {
            return true;
        }
    }
    return false;
}

/// Whether @p text holds a character that quote_shell_argument(kCmd) cannot quote.
[[nodiscard]] bool has_cmd_unsafe_character(const std::string_view text) noexcept {
    for (const char character : text) {
        if ((character == '"') || (character == '%')) {
            return true;
        }
    }
    return false;
}

/// check_debug_settings()'s rules for one field, with the field's name put in @p field on error.
[[nodiscard]] takt::Status check_named_field(const std::string_view text, const std::size_t max_bytes,
                                             const bool required, const bool reject_shell_characters,
                                             const char* const name, std::string& field) noexcept {
    if ((required && only_spaces(text)) || has_line_break_or_nul(text) ||
        (reject_shell_characters && has_cmd_unsafe_character(text))) {
        field = name;
        return takt::Status::kInvalidArgument;
    }
    if (text.size() > max_bytes) {
        field = name;
        return takt::Status::kResourceLimit;
    }
    return takt::Status::kOk;
}

/// check_named_field() without the field name: gdb_command_line()'s gdb and symbols.
[[nodiscard]] takt::Status check_text(const std::string_view text, const std::size_t max_bytes, const bool required,
                                      const bool reject_shell_characters) noexcept {
    if ((required && only_spaces(text)) || has_line_break_or_nul(text) ||
        (reject_shell_characters && has_cmd_unsafe_character(text))) {
        return takt::Status::kInvalidArgument;
    }
    return (text.size() > max_bytes) ? takt::Status::kResourceLimit : takt::Status::kOk;
}

/// gdb_run_script()'s and gdb_core_script()'s first three lines.
void append_gdb_head(std::string& out) noexcept {
    out += "set pagination off\n";
    out += "set confirm off\n";
    out += "set print thread-events off\n";
}

/// "set sysroot <sysroot>", the sysroot's '\'s written as '/', when it is not empty.
void append_sysroot(std::string& out, const std::string_view sysroot) noexcept {
    if (sysroot.empty()) {
        return;
    }
    out += "set sysroot ";
    for (const char character : sysroot) {
        out.push_back((character == '\\') ? '/' : character);
    }
    out.push_back('\n');
}

/// The settings' commands, each trimmed of spaces and on a line of its own.
void append_commands(std::string& out, const std::vector<std::string>& commands) noexcept {
    for (const std::string& command : commands) {
        out += trim_spaces(command);
        out.push_back('\n');
    }
}

[[nodiscard]] bool is_blank(const std::string_view line) noexcept {
    for (const char character : line) {
        if ((character != ' ') && (character != '\t')) {
            return false;
        }
    }
    return true;
}

/// "Program received signal ", "Program terminated with signal ", or a thread stopped by a signal.
[[nodiscard]] bool is_signal_stop(const std::string_view line) noexcept {
    if (begins_with(line, "Program received signal ") || begins_with(line, "Program terminated with signal ")) {
        return true;
    }
    constexpr std::string_view kThread{"Thread "};
    if (!begins_with(line, kThread)) {
        return false;
    }
    const std::size_t digits{digit_run(line, kThread.size())};
    if ((digits == 0U) || (digits > 9U)) {
        return false;
    }
    const std::string_view rest{line.substr(kThread.size() + digits)};
    if (begins_with(rest, " received signal ")) {
        return true;
    }
    constexpr std::string_view kNamed{" \""};
    if (!begins_with(rest, kNamed)) {
        return false;
    }
    const std::size_t quote{rest.find('"', kNamed.size())};
    return (quote != std::string_view::npos) && begins_with(rest.substr(quote + 1U), " received signal ");
}

/// "#" then 1 … 9 digits then a space.
[[nodiscard]] bool is_frame(const std::string_view line) noexcept {
    if (line.empty() || (line.front() != '#')) {
        return false;
    }
    const std::size_t digits{digit_run(line, 1U)};
    const std::size_t after_digits{1U + digits};
    return (digits >= 1U) && (digits <= 9U) && (after_digits < line.size()) && (line[after_digits] == ' ');
}

/// "Thread ", 1 … 9 digits, " (", and the line ends in "):".
[[nodiscard]] bool is_thread_heading(const std::string_view line) noexcept {
    constexpr std::string_view kThread{"Thread "};
    if (!begins_with(line, kThread)) {
        return false;
    }
    const std::size_t digits{digit_run(line, kThread.size())};
    if ((digits == 0U) || (digits > 9U)) {
        return false;
    }
    const std::size_t pos{kThread.size() + digits};
    return (pos < line.size()) && (line[pos] == ' ') && ((pos + 1U) < line.size()) && (line[pos + 1U] == '(') &&
           ends_with(line, "):");
}

/// gdb_line_level()'s kStop, kTrace and kExit/kWarning levels among @p levels.
[[nodiscard]] Level stop_level(const LevelSet& levels) noexcept {
    return levels.contains(Level::kFatal) ? Level::kFatal : levels.at(levels.size() - 1U);
}

[[nodiscard]] Level trace_level(const LevelSet& levels) noexcept {
    return levels.contains(Level::kError) ? Level::kError : stop_level(levels);
}

[[nodiscard]] Level warning_level(const LevelSet& levels) noexcept {
    return levels.contains(Level::kWarn) ? Level::kWarn : trace_level(levels);
}

}  // namespace

takt::Status check_debug_settings(const DebugSettings& settings, std::string& field) noexcept {
    field.clear();
    takt::Status status{check_named_field(settings.program, kMaxDebugPathBytes, true, false, "program", field)};
    if (!takt::is_ok(status)) {
        return status;
    }
    status = check_named_field(settings.arguments, kMaxDebugArgumentsBytes, false, false, "arguments", field);
    if (!takt::is_ok(status)) {
        return status;
    }
    status = check_named_field(settings.folder, kMaxDebugPathBytes, false, false, "folder", field);
    if (!takt::is_ok(status)) {
        return status;
    }
    status = check_named_field(settings.gdbserver, kMaxDebugToolBytes, true, false, "gdbserver", field);
    if (!takt::is_ok(status)) {
        return status;
    }
    status = check_named_field(settings.gdb, kMaxDebugToolBytes, true, false, "gdb", field);
    if (!takt::is_ok(status)) {
        return status;
    }
    status = check_named_field(settings.symbols, kMaxDebugPathBytes, false, true, "symbols", field);
    if (!takt::is_ok(status)) {
        return status;
    }
    status = check_named_field(settings.sysroot, kMaxDebugPathBytes, false, true, "sysroot", field);
    if (!takt::is_ok(status)) {
        return status;
    }
    if (settings.commands.size() > kMaxGdbCommands) {
        field = "commands";
        return takt::Status::kResourceLimit;
    }
    for (const std::string& command : settings.commands) {
        status = check_named_field(command, kMaxGdbCommandBytes, true, false, "commands", field);
        if (!takt::is_ok(status)) {
            return status;
        }
    }
    return takt::Status::kOk;
}

bool quote_shell_argument(const std::string_view text, const Shell shell, std::string& out) noexcept {
    out.clear();
    if (has_line_break_or_nul(text)) {
        return false;
    }
    if (shell == Shell::kPosix) {
        out.push_back('\'');
        for (const char character : text) {
            if (character == '\'') {
                out += "'\\''";
            } else {
                out.push_back(character);
            }
        }
        out.push_back('\'');
        return true;
    }
    if (shell != Shell::kCmd) {
        return false;
    }
    if (has_cmd_unsafe_character(text)) {
        return false;
    }
    out.push_back('"');
    out += text;
    std::size_t trailing_backslashes{0U};
    while ((trailing_backslashes < text.size()) && (text[text.size() - 1U - trailing_backslashes] == '\\')) {
        ++trailing_backslashes;
    }
    out.append(trailing_backslashes, '\\');
    out.push_back('"');
    return true;
}

std::string gdbserver_command(const DebugSettings& settings) noexcept {
    // stdbuf, where the server has it, keeps the program's output coming line by line although it is a pipe.
    std::string command{kStdbufWrapperTest};
    std::string quoted{};
    if (!settings.folder.empty()) {
        command += "cd ";
        const std::string_view folder{settings.folder};
        if ((folder == "~") || begins_with(folder, "~/")) {
            // The home folder: quoting would keep the '~' from being expanded.
            command += "\"$HOME\"";
            if (folder.size() > 1U) {
                static_cast<void>(quote_shell_argument(folder.substr(1U), Shell::kPosix, quoted));
                command += quoted;
            }
        } else {
            static_cast<void>(quote_shell_argument(settings.folder, Shell::kPosix, quoted));
            command += quoted;
        }
        command += " && ";
    }
    command += "exec ";
    command += settings.gdbserver;
    command += " $w --once - ";
    static_cast<void>(quote_shell_argument(settings.program, Shell::kPosix, quoted));
    command += quoted;
    const std::string_view arguments{trim_spaces(settings.arguments)};
    if (!arguments.empty()) {
        command.push_back(' ');
        command += arguments;
    }
    return command;
}

bool parse_listening_port(const std::string_view line, std::uint16_t& port) noexcept {
    constexpr std::string_view kPrefix{"Listening on port "};
    if (!begins_with(line, kPrefix)) {
        return false;
    }
    const std::string_view digits{line.substr(kPrefix.size())};
    if (digits.empty() || (digits.size() > 5U)) {
        return false;
    }
    std::uint32_t value{0U};
    for (const char character : digits) {
        if (!is_decimal_digit(character)) {
            return false;
        }
        value = (value * 10U) + static_cast<std::uint32_t>(character - '0');
    }
    if ((value == 0U) || (value > 65535U)) {
        return false;
    }
    port = static_cast<std::uint16_t>(value);
    return true;
}

bool is_stdio_ready_line(const std::string_view line) noexcept {
    return line == "Remote debugging using stdio";
}

GdbserverLine classify_gdbserver_line(const std::string_view line) noexcept {
    if (begins_with(line, "Process ")) {
        return contains(line, " created; pid = ") ? GdbserverLine::kInfo : GdbserverLine::kProgram;
    }
    if (begins_with(line, "Listening on port ") || begins_with(line, "Remote debugging from host ") ||
        (line == "Remote debugging using stdio") || (line == "stdin/stdout redirected") ||
        begins_with(line, "Child exited with status ") || begins_with(line, "Killing process(es):") ||
        begins_with(line, "Detaching from process ") || begins_with(line, "Remote side has terminated connection") ||
        (line == "Exiting")) {
        return GdbserverLine::kInfo;
    }
    if (begins_with(line, "Child terminated with signal ") || begins_with(line, "During startup program ") ||
        begins_with(line, "Cannot exec ") || begins_with(line, "Cannot attach to ") ||
        begins_with(line, "Can't bind address") || begins_with(line, "Can't open socket") ||
        begins_with(line, "gdbserver: ")) {
        return GdbserverLine::kError;
    }
    return GdbserverLine::kProgram;
}

std::string gdb_run_script(const DebugSettings& settings, const std::uint16_t local_port) noexcept {
    std::string script{};
    append_gdb_head(script);
    script += "handle all nostop noprint pass\n";
    script += "handle SIGSEGV SIGBUS SIGILL SIGFPE SIGABRT SIGSYS stop print pass\n";
    append_sysroot(script, settings.sysroot);
    script += "target remote 127.0.0.1:";
    script += std::to_string(local_port);
    script.push_back('\n');
    append_commands(script, settings.commands);
    script += "continue\n";
    script += "thread apply all bt\n";
    return script;
}

std::string gdb_core_script(const DebugSettings& settings) noexcept {
    std::string script{};
    append_gdb_head(script);
    append_sysroot(script, settings.sysroot);
    append_commands(script, settings.commands);
    return script;
}

takt::Status gdb_command_line(const DebugSettings& settings, const std::string_view script_path,
                              const std::string_view core_path, const Shell shell, std::string& line) noexcept {
    line.clear();
    takt::Status status{check_text(settings.gdb, kMaxDebugToolBytes, true, false)};
    if (!takt::is_ok(status)) {
        return status;
    }
    status = check_text(settings.symbols, kMaxDebugPathBytes, false, true);
    if (!takt::is_ok(status)) {
        return status;
    }
    if (script_path.empty() || (!core_path.empty() && settings.symbols.empty())) {
        return takt::Status::kInvalidArgument;
    }
    std::string quoted_script{};
    if (!quote_shell_argument(script_path, shell, quoted_script)) {
        return takt::Status::kInvalidArgument;
    }
    std::string quoted_symbols{};
    if (!settings.symbols.empty() && !quote_shell_argument(settings.symbols, shell, quoted_symbols)) {
        return takt::Status::kInvalidArgument;
    }
    std::string quoted_core{};
    if (!core_path.empty() && !quote_shell_argument(core_path, shell, quoted_core)) {
        return takt::Status::kInvalidArgument;
    }
    std::string command{trim_spaces(settings.gdb)};
    if (core_path.empty()) {
        command += " -q -batch -x ";
        command += quoted_script;
        if (!settings.symbols.empty()) {
            command.push_back(' ');
            command += quoted_symbols;
        }
    } else {
        command += " -q -batch -ix ";
        command += quoted_script;
        command += " -ex \"thread apply all bt\" ";
        command += quoted_symbols;
        command.push_back(' ');
        command += quoted_core;
    }
    line = command;
    return takt::Status::kOk;
}

GdbLine GdbLineReader::read(const std::string_view line) noexcept {
    if (is_blank(line)) {
        after_stop_ = 0U;
        return GdbLine::kSkip;
    }
    if (is_signal_stop(line)) {
        after_stop_ = kMaxStopLines;
        return GdbLine::kStop;
    }
    if (after_stop_ > 0U) {
        --after_stop_;
        return GdbLine::kTrace;
    }
    if (is_frame(line) || is_thread_heading(line)) {
        return GdbLine::kTrace;
    }
    if (begins_with(line, "warning: ")) {
        return GdbLine::kWarning;
    }
    if (begins_with(line, "[Inferior ") && contains(line, ") exited with code ")) {
        return GdbLine::kExit;
    }
    return GdbLine::kInfo;
}

Level gdb_line_level(const GdbLine kind, const LevelSet& levels) noexcept {
    switch (kind) {
        case GdbLine::kStop:
            return stop_level(levels);
        case GdbLine::kTrace:
            return trace_level(levels);
        case GdbLine::kWarning:
        case GdbLine::kExit:
            return warning_level(levels);
        case GdbLine::kInfo:
        case GdbLine::kSkip:
            return levels.contains(Level::kInfo) ? Level::kInfo : levels.default_level();
    }
    return levels.default_level();
}

}  // namespace logw
