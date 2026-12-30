// GdbSession: gdb on this machine through its machine interface. See gdb_session.hpp.
#include "logw/terminal/gdb_session.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "takt/containers/span.hpp"

namespace logw {
namespace {

constexpr std::chrono::milliseconds kStep{50};

/// A decimal number of 1 … 9 digits; 0 for anything else.
std::uint32_t number_of(const std::string_view text) noexcept {
    std::uint32_t value{0U};
    if (text.empty() || (text.size() > 9U)) {
        return 0U;
    }
    for (const char character : text) {
        if ((character < '0') || (character > '9')) {
            return 0U;
        }
        value = (value * 10U) + static_cast<std::uint32_t>(character - '0');
    }
    return value;
}

/// An octal number of 1 … 9 digits (gdb writes exit codes in octal: exit-code="012" is 10); 0 for anything else.
std::uint32_t octal_of(const std::string_view text) noexcept {
    std::uint32_t value{0U};
    if (text.empty() || (text.size() > 9U)) {
        return 0U;
    }
    for (const char character : text) {
        if ((character < '0') || (character > '7')) {
            return 0U;
        }
        value = (value * 8U) + static_cast<std::uint32_t>(character - '0');
    }
    return value;
}

std::string trimmed(const std::string_view text) noexcept {
    const std::size_t first{text.find_first_not_of(" \t")};
    if (first == std::string_view::npos) {
        return std::string{};
    }
    const std::size_t last{text.find_last_not_of(" \t")};
    return std::string{text.substr(first, last - first + 1U)};
}

DebugFrame frame_of(const MiRecord& record, const std::uint32_t node) noexcept {
    DebugFrame frame{};
    frame.level = number_of(mi_text(record, node, "level"));
    frame.function = std::string{mi_text(record, node, "func")};
    if (frame.function.empty()) {
        frame.function = "??";
    }
    frame.file = std::string{mi_text(record, node, "file")};
    frame.fullname = std::string{mi_text(record, node, "fullname")};
    frame.line = number_of(mi_text(record, node, "line"));
    frame.address = std::string{mi_text(record, node, "addr")};
    frame.library = std::string{mi_text(record, node, "from")};
    return frame;
}

/// "divide at crash.c:5", "clone from /lib/libc.so.6", or "0x1235 in ??".
std::string where_text(const DebugFrame& frame) noexcept {
    std::string text{frame.function};
    if (!frame.file.empty() && (frame.line > 0U)) {
        text += " at " + frame.file + ":" + std::to_string(frame.line);
    } else if (!frame.library.empty()) {
        text += " from " + frame.library;
    } else if (!frame.address.empty()) {
        text = frame.address + " in " + text;
    } else {
        // Nothing more is known.
    }
    return text;
}

}  // namespace

GdbSession::~GdbSession() {
    stop();
}

takt::Status GdbSession::start(const DebugSettings& settings, std::string& command_line) noexcept {
    command_line.clear();
    if (gdb_.started() || !ended_.load()) {
        return takt::Status::kAlreadyRunning;
    }
    // The same checks of gdb and the symbols as a batch run's command line.
    std::string checked{};
    takt::Status status{gdb_command_line(settings, "s", std::string_view{}, kLocalShell, checked)};
    if (!takt::is_ok(status)) {
        return status;
    }
    std::string line{trimmed(settings.gdb) + " -q --interpreter=mi2"};
    if (!settings.symbols.empty()) {
        std::string quoted{};
        if (!quote_shell_argument(settings.symbols, kLocalShell, quoted)) {
            return takt::Status::kInvalidArgument;
        }
        line += " " + quoted;
    }
    sysroot_ = settings.sysroot;
    commands_ = settings.commands;
    {
        const std::lock_guard<std::mutex> lock{queue_mutex_};
        queue_.clear();
        raw_.clear();
        dropped_ = 0U;
    }
    pending_.clear();
    console_.clear();
    console_partial_.clear();
    log_lines_.clear();
    threads_.clear();
    frames_.clear();
    variables_.clear();
    breakpoints_.clear();
    thread_id_.clear();
    frame_level_ = 0U;
    stop_text_.clear();
    stop_frame_ = DebugFrame{};
    exit_text_.clear();
    line_.clear();
    static_cast<void>(output_.close());
    static_cast<void>(input_.close());
    status = gdb_.start(line, output_, input_);
    if (!takt::is_ok(status)) {
        return status;
    }
    ended_.store(false);
    state_ = DebugState::kStarting;
    reader_ = std::thread{[this]() noexcept { read_output(); }};
    command_line = line;
    return takt::Status::kOk;
}

void GdbSession::connect(const std::uint16_t port) noexcept {
    send(Purpose::kNone, "-gdb-set pagination off");
    send(Purpose::kNone, "-gdb-set confirm off");
    send(Purpose::kNone, "-gdb-set mi-async on");  // So that -exec-interrupt works while the program runs.
    if (!sysroot_.empty()) {
        std::string sysroot{sysroot_};
        std::replace(sysroot.begin(), sysroot.end(), '\\', '/');
        send(Purpose::kConsole, "-interpreter-exec console " + mi_quote("set sysroot " + sysroot));
    }
    send(Purpose::kNone, "-target-select remote 127.0.0.1:" + std::to_string(port));
    for (const std::string& command : commands_) {
        const std::string text{trimmed(command)};
        if (!text.empty()) {
            send(Purpose::kConsole, "-interpreter-exec console " + mi_quote(text));
        }
    }
    send(Purpose::kRunToMain, "-break-insert -t main");  // Its answer, whatever it is, is followed by a continue.
}

void GdbSession::continue_running() noexcept {
    if (state_ == DebugState::kStopped) {
        send(Purpose::kNone, "-exec-continue");
    }
}

void GdbSession::interrupt() noexcept {
    if (state_ == DebugState::kRunning) {
        send(Purpose::kNone, "-exec-interrupt");
    }
}

void GdbSession::next() noexcept {
    if (state_ == DebugState::kStopped) {
        send(Purpose::kNone, "-exec-next");
    }
}

void GdbSession::step() noexcept {
    if (state_ == DebugState::kStopped) {
        send(Purpose::kNone, "-exec-step");
    }
}

void GdbSession::finish() noexcept {
    if (state_ == DebugState::kStopped) {
        send(Purpose::kNone, "-exec-finish");
    }
}

void GdbSession::insert_breakpoint(const std::string& file, const std::uint32_t line) noexcept {
    std::string location{file};
    std::replace(location.begin(), location.end(), '\\', '/');
    send(Purpose::kBreakpoint, "-break-insert " + mi_quote(location + ":" + std::to_string(line)));
    send(Purpose::kBreakList, "-break-list");
}

void GdbSession::delete_breakpoint(const std::string& number) noexcept {
    send(Purpose::kNone, "-break-delete " + number);
    send(Purpose::kBreakList, "-break-list");
}

void GdbSession::enable_breakpoint(const std::string& number, const bool enabled) noexcept {
    send(Purpose::kNone, (enabled ? "-break-enable " : "-break-disable ") + number);
    send(Purpose::kBreakList, "-break-list");
}

void GdbSession::select_thread(const std::string& id) noexcept {
    if (state_ != DebugState::kStopped) {
        return;
    }
    thread_id_ = id;
    frame_level_ = 0U;
    send(Purpose::kFrames, "-stack-list-frames --thread " + id + " 0 " + std::to_string(kMaxDebugFrames - 1U));
    send(Purpose::kVariables, "-stack-list-variables --thread " + id + " --frame 0 --simple-values");
}

void GdbSession::select_frame(const std::uint32_t level) noexcept {
    if ((state_ != DebugState::kStopped) || thread_id_.empty()) {
        return;
    }
    frame_level_ = level;
    send(Purpose::kVariables,
         "-stack-list-variables --thread " + thread_id_ + " --frame " + std::to_string(level) + " --simple-values");
}

void GdbSession::console(const std::string& command) noexcept {
    const std::string text{trimmed(command)};
    if (text.empty()) {
        return;
    }
    add_console("(gdb) " + text + "\n");
    send(Purpose::kConsole, "-interpreter-exec console " + mi_quote(text));
}

void GdbSession::stop() noexcept {
    if (gdb_.started()) {
        if (!ended_.load()) {
            send(Purpose::kNone, "-gdb-exit");
            // Bounded: at most a second for gdb to end by itself (it ends the program on its way out).
            for (std::uint32_t step{0U}; (step < 20U) && !ended_.load(); ++step) {
                std::this_thread::sleep_for(kStep);
            }
            if (!ended_.load()) {
                gdb_.terminate(true);
            }
        }
        static_cast<void>(input_.close());
        if (reader_.joinable()) {
            reader_.join();
        }
        std::int32_t code{0};
        if (gdb_.wait(std::chrono::milliseconds{2000}, code) == takt::Status::kTimeout) {
            gdb_.terminate(true);
            static_cast<void>(gdb_.wait(std::chrono::milliseconds{2000}, code));
        }
        static_cast<void>(output_.close());
    }
    if (reader_.joinable()) {
        reader_.join();
    }
    if (state_ != DebugState::kIdle) {
        state_ = DebugState::kEnded;
    }
}

std::vector<GdbSession::LogLine> GdbSession::take_log_lines() noexcept {
    std::vector<LogLine> lines{};
    lines.swap(log_lines_);
    return lines;
}

void GdbSession::send(const Purpose purpose, const std::string& command) noexcept {
    if (!input_.is_open()) {
        return;
    }
    const std::int64_t token{next_token_};
    ++next_token_;
    if (purpose != Purpose::kNone) {
        pending_.push_back(Pending{token, purpose});
    }
    const std::string text{std::to_string(token) + command + "\n"};
    // Deviation (MISRA C++:2023 Rule 8.2.5): the command is written as its bytes.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto* const bytes{reinterpret_cast<const std::uint8_t*>(text.data())};
    if (!takt::is_ok(input_.write_all(takt::Span<const std::uint8_t>{bytes, text.size()}))) {
        static_cast<void>(input_.close());  // gdb has gone: its end is seen by the reader.
    }
}

GdbSession::Purpose GdbSession::take_pending(const std::int64_t token) noexcept {
    Purpose purpose{Purpose::kNone};
    const auto found{std::find_if(pending_.begin(), pending_.end(),
                                  [token](const Pending& pending) noexcept { return pending.token == token; })};
    if (found != pending_.end()) {
        purpose = found->purpose;
        pending_.erase(found);
    }
    return purpose;
}

void GdbSession::read_output() noexcept {
    std::array<std::uint8_t, 16384U> buffer{};
    bool ended{false};
    bool cut{false};  // The line has grown past kMaxMiLineBytes: the rest of it is dropped.
    // Not bounded by a count: until gdb's output ends (gdb ended, or was ended by stop()).
    while (!ended) {
        const takt::Result<std::size_t> got{output_.read(takt::Span<std::uint8_t>{buffer.data(), buffer.size()})};
        ended = !got.has_value() || (got.value() == 0U);
        const std::size_t count{ended ? 0U : got.value()};
        for (std::size_t i{0U}; i < count; ++i) {
            const char character{static_cast<char>(buffer[i])};
            if (character == '\n') {
                take_line(line_, this);
                line_.clear();
                cut = false;
            } else if (line_.size() < kMaxMiLineBytes) {
                line_.push_back(character);
            } else if (!cut) {
                cut = true;  // Too long for a record: it is dropped when its end comes (parse fails: raw text).
            } else {
                // The rest of a line that is too long.
            }
        }
    }
    if (!line_.empty()) {
        take_line(line_, this);
        line_.clear();
    }
    ended_.store(true);
}

void GdbSession::take_line(std::string_view line, void* const context) noexcept {
    GdbSession* const self{static_cast<GdbSession*>(context)};
    while (!line.empty() && (line.back() == '\r')) {
        line.remove_suffix(1U);
    }
    MiRecord record{};
    const takt::Status parsed{parse_mi_record(line, record)};
    const std::lock_guard<std::mutex> lock{self->queue_mutex_};
    if (takt::is_ok(parsed)) {
        if (record.kind == MiRecordKind::kPrompt) {
            return;
        }
        if ((self->queue_.size() < kMaxMiQueue) && (self->queued_bytes_ + line.size() <= kMaxMiQueueBytes)) {
            self->queued_bytes_ += line.size();  // The record holds about the line's bytes.
            self->queue_.push_back(std::move(record));
        } else {
            ++self->dropped_;
        }
    } else if (!line.empty()) {
        // Not MI: gdb's standard error (its warnings), merged into the same pipe.
        if ((self->raw_.size() < kMaxMiQueue) && (self->queued_bytes_ + line.size() <= kMaxMiQueueBytes)) {
            self->queued_bytes_ += line.size();
            self->raw_.emplace_back(line);
        } else {
            ++self->dropped_;
        }
    } else {
        // An empty line: nothing.
    }
}

bool GdbSession::update() noexcept {
    std::vector<MiRecord> records{};
    std::vector<std::string> raw{};
    {
        const std::lock_guard<std::mutex> lock{queue_mutex_};
        records.swap(queue_);
        raw.swap(raw_);
        queued_bytes_ = 0U;
    }
    bool changed{!records.empty() || !raw.empty()};
    for (const std::string& text : raw) {
        add_console(text + "\n");
    }
    for (const MiRecord& record : records) {
        apply(record);
    }
    if (ended_.load() && (state_ != DebugState::kEnded) && (state_ != DebugState::kIdle)) {
        // gdb has ended (stop(), or by itself): nothing more will come.
        state_ = DebugState::kEnded;
        changed = true;
    }
    return changed;
}

void GdbSession::apply(const MiRecord& record) noexcept {
    switch (record.kind) {
        case MiRecordKind::kConsole:
        case MiRecordKind::kTarget:
        case MiRecordKind::kLog:
            add_console(record.text);
            break;
        case MiRecordKind::kExec:
            if (record.klass == "running") {
                state_ = DebugState::kRunning;
                forget_where();  // A running program's stack is not known until it stops again.
            } else if (record.klass == "stopped") {
                on_stopped(record);
            } else {
                // Another exec record: nothing shown.
            }
            break;
        case MiRecordKind::kNotify:
            if ((record.klass == "breakpoint-created") || (record.klass == "breakpoint-modified") ||
                (record.klass == "breakpoint-deleted")) {
                // Breakpoints changed by a console command or by a hit (its count): the list is asked for again.
                send(Purpose::kBreakList, "-break-list");
            }
            break;
        case MiRecordKind::kResult:
            on_result(record, (record.token >= 0) ? take_pending(record.token) : Purpose::kNone);
            break;
        case MiRecordKind::kStatus:
        case MiRecordKind::kPrompt:
        default:
            break;
    }
}

void GdbSession::forget_where() noexcept {
    threads_.clear();
    frames_.clear();
    variables_.clear();
}

void GdbSession::on_stopped(const MiRecord& record) noexcept {
    // What an earlier stop's answers told is stale now: the new answers (ask_where()) replace it.
    forget_where();
    const std::string_view reason{mi_text(record, 0U, "reason")};
    if ((reason == "exited-normally") || (reason == "exited") || (reason == "exited-signalled")) {
        state_ = DebugState::kExited;
        if (reason == "exited-normally") {
            exit_text_ = "exited normally";
        } else if (reason == "exited") {
            exit_text_ = "exited with code " + std::to_string(octal_of(mi_text(record, 0U, "exit-code")));
        } else {
            exit_text_ = "killed by " + std::string{mi_text(record, 0U, "signal-name")};
        }
        add_log("the program " + exit_text_, reason == "exited-signalled");
        return;
    }
    state_ = DebugState::kStopped;
    const std::uint32_t frame{mi_child(record, 0U, "frame")};
    stop_frame_ = (frame != kNoMiNode) ? frame_of(record, frame) : DebugFrame{};
    const std::string_view thread{mi_text(record, 0U, "thread-id")};
    if (!thread.empty()) {
        thread_id_ = std::string{thread};
    }
    frame_level_ = 0U;
    bool crash{false};
    if (reason == "breakpoint-hit") {
        stop_text_ = "breakpoint " + std::string{mi_text(record, 0U, "bkptno")};
    } else if (reason == "end-stepping-range") {
        stop_text_ = "step";
    } else if (reason == "function-finished") {
        stop_text_ = "returned";
        const std::string_view value{mi_text(record, 0U, "return-value")};
        if (!value.empty()) {
            stop_text_ += " " + std::string{value};
        }
    } else if (reason == "signal-received") {
        const std::string_view name{mi_text(record, 0U, "signal-name")};
        stop_text_ = "signal " + std::string{name} + " (" + std::string{mi_text(record, 0U, "signal-meaning")} + ")";
        // A pause (-exec-interrupt) stops with SIGINT; that is no crash.
        crash = (name != "SIGINT") && (name != "SIGTRAP") && (name != "0");
        if (name == "SIGINT") {
            stop_text_ = "paused";
        }
    } else if (reason.empty()) {
        stop_text_ = "stopped";
    } else {
        stop_text_ = std::string{reason};
    }
    add_log(((stop_text_ == "stopped") ? std::string{"stopped in "} : ("stopped (" + stop_text_ + ") in ")) +
                where_text(stop_frame_),
            crash);
    ask_where();
}

void GdbSession::ask_where() noexcept {
    send(Purpose::kThreads, "-thread-info");
    if (!thread_id_.empty()) {
        send(Purpose::kFrames,
             "-stack-list-frames --thread " + thread_id_ + " 0 " + std::to_string(kMaxDebugFrames - 1U));
        send(Purpose::kVariables, "-stack-list-variables --thread " + thread_id_ + " --frame 0 --simple-values");
    }
}

void GdbSession::on_result(const MiRecord& record, const Purpose purpose) noexcept {
    if (record.klass == "error") {
        const std::string_view message{mi_text(record, 0U, "msg")};
        add_console(std::string{message} + "\n");
        if (purpose == Purpose::kRunToMain) {
            send(Purpose::kNone, "-exec-continue");  // No main known: the program just runs.
        }
        return;
    }
    if ((record.klass == "running") && (state_ != DebugState::kExited)) {
        state_ = DebugState::kRunning;
    }
    if (record.klass == "exit") {
        state_ = DebugState::kEnded;
        return;
    }
    switch (purpose) {
        case Purpose::kRunToMain:
            send(Purpose::kNone, "-exec-continue");
            break;
        case Purpose::kThreads: {
            threads_.clear();
            const std::uint32_t list{mi_child(record, 0U, "threads")};
            for (const std::uint32_t node : mi_children(record, list)) {
                DebugThread thread{};
                thread.id = std::string{mi_text(record, node, "id")};
                thread.target_id = std::string{mi_text(record, node, "target-id")};
                thread.name = std::string{mi_text(record, node, "name")};
                thread.running = mi_text(record, node, "state") == "running";
                const std::uint32_t frame{mi_child(record, node, "frame")};
                if (frame != kNoMiNode) {
                    thread.frame = frame_of(record, frame);
                }
                threads_.push_back(std::move(thread));
            }
            break;
        }
        case Purpose::kFrames: {
            frames_.clear();
            const std::uint32_t list{mi_child(record, 0U, "stack")};
            for (const std::uint32_t node : mi_children(record, list)) {
                frames_.push_back(frame_of(record, node));
            }
            break;
        }
        case Purpose::kVariables: {
            variables_.clear();
            const std::uint32_t list{mi_child(record, 0U, "variables")};
            for (const std::uint32_t node : mi_children(record, list)) {
                DebugVariable variable{};
                variable.name = std::string{mi_text(record, node, "name")};
                variable.type = std::string{mi_text(record, node, "type")};
                variable.value = std::string{mi_text(record, node, "value")};
                variable.argument = mi_text(record, node, "arg") == "1";
                variables_.push_back(std::move(variable));
            }
            break;
        }
        case Purpose::kBreakList: {
            breakpoints_.clear();
            const std::uint32_t table{mi_child(record, 0U, "BreakpointTable")};
            const std::uint32_t body{mi_child(record, table, "body")};
            for (const std::uint32_t node : mi_children(record, body)) {
                on_breakpoint(record, node);
            }
            break;
        }
        case Purpose::kBreakpoint:
        case Purpose::kConsole:
        case Purpose::kNone:
        default:
            break;
    }
}

void GdbSession::on_breakpoint(const MiRecord& record, const std::uint32_t node) noexcept {
    if ((node >= record.nodes.size()) || (record.nodes[node].kind != MiValueKind::kTuple)) {
        return;
    }
    DebugBreakpoint breakpoint{};
    breakpoint.number = std::string{mi_text(record, node, "number")};
    breakpoint.file = std::string{mi_text(record, node, "file")};
    breakpoint.fullname = std::string{mi_text(record, node, "fullname")};
    breakpoint.line = number_of(mi_text(record, node, "line"));
    breakpoint.function = std::string{mi_text(record, node, "func")};
    breakpoint.location = std::string{mi_text(record, node, "original-location")};
    breakpoint.enabled = mi_text(record, node, "enabled") != "n";
    breakpoint.hits = number_of(mi_text(record, node, "times"));
    if (!breakpoint.number.empty()) {
        breakpoints_.push_back(std::move(breakpoint));
    }
}

void GdbSession::add_console(const std::string_view text) noexcept {
    // Bounded by the text: each newline ends a line; what follows the last one waits for the next text.
    for (const char character : text) {
        if (character == '\n') {
            console_.push_back(console_partial_);
            console_partial_.clear();
            ++console_appended_;
        } else if (console_partial_.size() < kMaxTailLineBytes) {
            console_partial_.push_back(character);
        } else {
            // A line longer than that is cut.
        }
    }
    if (console_.size() > kMaxConsoleLines) {
        const std::size_t extra{console_.size() - kMaxConsoleLines};
        console_.erase(console_.begin(), console_.begin() + static_cast<std::ptrdiff_t>(extra));
    }
}

void GdbSession::add_log(std::string text, const bool crash) noexcept {
    if (log_lines_.size() < kMaxDebugLogLines) {
        log_lines_.push_back(LogLine{std::move(text), crash});
    }
}

}  // namespace logw
