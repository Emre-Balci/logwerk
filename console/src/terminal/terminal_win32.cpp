// The Windows terminal backend (console host and Windows Terminal): see terminal.hpp. The state that the console
// control handler and close() need lives in this file, because only one Terminal can be open at a time.

// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "logw/terminal/keys.hpp"
#include "logw/terminal/terminal.hpp"

namespace logw {
namespace {

std::atomic<bool> g_quit{false};
std::atomic<bool> g_in_use{false};

// What open() changed, to be restored by close().
struct Saved final {
    HANDLE input{nullptr};
    HANDLE output{nullptr};
    DWORD input_mode{0U};
    DWORD output_mode{0U};
    UINT output_code_page{0U};
    bool own_input{false};  // input is CONIN$, opened by open() because standard input is not a console.
};
Saved g_saved{};
// A UTF-16 high surrogate read, waiting for its low one.
wchar_t g_high_surrogate{L'\0'};

constexpr std::uint32_t kMaxWriteTries{100000U};
constexpr DWORD kReadChunk{32U};
constexpr std::uint32_t kMaxReadRounds{64U};

// Runs on a thread the system creates. Ctrl+C and Ctrl+Break normally arrive as keys (processed input is off);
// this covers the rest (a GenerateConsoleCtrlEvent, closing the window, logging off).
BOOL WINAPI on_control(const DWORD control) noexcept {
    static_cast<void>(control);
    g_quit.store(true);
    return TRUE;
}

takt::Status write_all(const std::string_view text) noexcept {
    std::size_t done{0U};
    std::uint32_t tries{0U};
    takt::Status status{takt::Status::kOk};
    while ((done < text.size()) && takt::is_ok(status)) {
        if (tries >= kMaxWriteTries) {
            status = takt::Status::kSystemError;
        } else {
            ++tries;
            const std::size_t left{text.size() - done};
            const DWORD chunk{(left > 0x10000000U) ? DWORD{0x10000000U} : static_cast<DWORD>(left)};
            DWORD written{0U};
            if ((::WriteFile(g_saved.output, text.data() + done, chunk, &written, nullptr) != FALSE) &&
                (written > 0U)) {
                done += written;
            } else {
                status = takt::Status::kSystemError;
            }
        }
    }
    return status;
}

/// The key of a virtual-key code without a character; kText (meaning none) for the others.
KeyCode virtual_key(const WORD code, const bool shift) noexcept {
    KeyCode key{KeyCode::kText};
    switch (code) {
        case VK_RETURN:
            key = KeyCode::kEnter;
            break;
        case VK_ESCAPE:
            key = KeyCode::kEscape;
            break;
        case VK_BACK:
            key = KeyCode::kBackspace;
            break;
        case VK_TAB:
            key = shift ? KeyCode::kBackTab : KeyCode::kTab;
            break;
        case VK_UP:
            key = KeyCode::kUp;
            break;
        case VK_DOWN:
            key = KeyCode::kDown;
            break;
        case VK_LEFT:
            key = KeyCode::kLeft;
            break;
        case VK_RIGHT:
            key = KeyCode::kRight;
            break;
        case VK_PRIOR:
            key = KeyCode::kPageUp;
            break;
        case VK_NEXT:
            key = KeyCode::kPageDown;
            break;
        case VK_HOME:
            key = KeyCode::kHome;
            break;
        case VK_END:
            key = KeyCode::kEnd;
            break;
        case VK_DELETE:
            key = KeyCode::kDelete;
            break;
        default:
            break;
    }
    return key;
}

/// Queues the key of one key-down @p event (its repeat count times, at most kMaxRepeat); a UTF-16 high surrogate
/// waits in @p high for the low one. True if it is Ctrl+C.
bool queue_key(const KEY_EVENT_RECORD& event, wchar_t& high, KeyQueue& queue) noexcept {
    constexpr WORD kMaxRepeat{64U};
    const wchar_t character{event.uChar.UnicodeChar};
    const bool shift{(event.dwControlKeyState & SHIFT_PRESSED) != 0U};
    Key key{make_key(virtual_key(event.wVirtualKeyCode, shift))};
    if (key.code != KeyCode::kText) {
        high = L'\0';
    } else if (character == L'\x03') {
        key = make_key(KeyCode::kInterrupt);
    } else if (character == L'\x15') {
        key = make_key(KeyCode::kClearLine);
    } else if ((character >= 0xD800) && (character <= 0xDBFF)) {
        high = character;  // The low surrogate comes in the next event.
    } else if ((character >= 0xDC00) && (character <= 0xDFFF)) {
        if (high != L'\0') {
            const char32_t code_point{0x10000U + ((static_cast<char32_t>(high) - 0xD800U) << 10U) +
                                      (static_cast<char32_t>(character) - 0xDC00U)};
            key = text_key(code_point);
        }
        high = L'\0';
    } else {
        key = text_key(static_cast<char32_t>(character));  // 0 (no character) gives no key.
        high = L'\0';
    }
    WORD repeat{(event.wRepeatCount > kMaxRepeat) ? kMaxRepeat : event.wRepeatCount};
    repeat = (repeat == 0U) ? WORD{1U} : repeat;
    for (WORD i{0U}; i < repeat; ++i) {
        static_cast<void>(queue.push(key));
    }
    return key.code == KeyCode::kInterrupt;
}

/// Reads the waiting console input events, queues their keys in @p queue; true if a key among them is Ctrl+C.
bool read_keys(KeyQueue& queue) noexcept {
    bool quit{false};
    std::array<INPUT_RECORD, kReadChunk> records{};
    for (std::uint32_t round{0U}; round < kMaxReadRounds; ++round) {
        DWORD waiting{0U};
        if ((::GetNumberOfConsoleInputEvents(g_saved.input, &waiting) == FALSE) || (waiting == 0U)) {
            break;
        }
        DWORD count{0U};
        if (::ReadConsoleInputW(g_saved.input, records.data(), kReadChunk, &count) == FALSE) {
            break;
        }
        for (DWORD i{0U}; i < count; ++i) {
            const INPUT_RECORD& record{records[i]};
            if ((record.EventType == KEY_EVENT) && (record.Event.KeyEvent.bKeyDown != FALSE)) {
                quit = queue_key(record.Event.KeyEvent, g_high_surrogate, queue) || quit;
            }
            // WINDOW_BUFFER_SIZE_EVENT and the rest only wake the wait: the size is compared afterwards.
        }
    }
    return quit;
}

bool is_handle(const HANDLE handle) noexcept {
    return (handle != INVALID_HANDLE_VALUE) && (handle != nullptr);
}

}  // namespace

Terminal::~Terminal() {
    close();
}

takt::Status Terminal::open() noexcept {
    const HANDLE output{::GetStdHandle(STD_OUTPUT_HANDLE)};
    DWORD output_mode{0U};
    // GetConsoleMode() fails on a pipe or a file: then this is not a console.
    if (!is_handle(output) || (::GetConsoleMode(output, &output_mode) == FALSE)) {
        return takt::Status::kNotSupported;
    }
    if (g_in_use.exchange(true)) {
        return takt::Status::kAlreadyRunning;
    }
    // Keys come from the console, so that standard input can be a pipe (`app | logwerk tail -`).
    HANDLE input{::GetStdHandle(STD_INPUT_HANDLE)};
    DWORD input_mode{0U};
    bool own_input{false};
    if (!is_handle(input) || (::GetConsoleMode(input, &input_mode) == FALSE)) {
        input = ::CreateFileW(L"CONIN$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, 0U, nullptr);
        own_input = is_handle(input);
        if (!own_input || (::GetConsoleMode(input, &input_mode) == FALSE)) {
            if (own_input) {
                static_cast<void>(::CloseHandle(input));
            }
            g_in_use.store(false);
            return takt::Status::kNotSupported;
        }
    }
    g_saved = Saved{input, output, input_mode, output_mode, ::GetConsoleOutputCP(), own_input};

    takt::Status status{takt::Status::kOk};
    const DWORD new_output{output_mode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING |
                           DISABLE_NEWLINE_AUTO_RETURN};
    if (::SetConsoleMode(output, new_output) == FALSE) {
        status = takt::Status::kNotSupported;  // No virtual-terminal processing: before Windows 10 1809.
    }
    // Keys one by one, without echo; size changes reported; processed input off (Ctrl+C arrives as a key);
    // ENABLE_EXTENDED_FLAGS without ENABLE_QUICK_EDIT_MODE turns quick edit off.
    if (takt::is_ok(status) && (::SetConsoleMode(input, ENABLE_WINDOW_INPUT | ENABLE_EXTENDED_FLAGS) == FALSE)) {
        status = takt::Status::kSystemError;
    }
    if (takt::is_ok(status) && (::SetConsoleOutputCP(CP_UTF8) == FALSE)) {
        status = takt::Status::kSystemError;
    }
    if (takt::is_ok(status) && (::SetConsoleCtrlHandler(&on_control, TRUE) == FALSE)) {
        status = takt::Status::kSystemError;
    }
    if (takt::is_ok(status)) {
        g_quit.store(false);
        open_ = true;
        last_size_ = size();
        keys_.clear();
        status = write_all(kEnterSequence);
        if (!takt::is_ok(status)) {
            close();
        }
    } else {
        static_cast<void>(::SetConsoleMode(input, input_mode));
        static_cast<void>(::SetConsoleMode(output, output_mode));
        static_cast<void>(::SetConsoleOutputCP(g_saved.output_code_page));
        if (g_saved.own_input) {
            static_cast<void>(::CloseHandle(input));
        }
        g_in_use.store(false);
    }
    return status;
}

void Terminal::close() noexcept {
    if (open_) {
        static_cast<void>(write_all(kLeaveSequence));
        static_cast<void>(::SetConsoleCtrlHandler(&on_control, FALSE));
        static_cast<void>(::SetConsoleMode(g_saved.input, g_saved.input_mode));
        static_cast<void>(::SetConsoleMode(g_saved.output, g_saved.output_mode));
        static_cast<void>(::SetConsoleOutputCP(g_saved.output_code_page));
        if (g_saved.own_input) {
            static_cast<void>(::CloseHandle(g_saved.input));
        }
        g_saved.own_input = false;
        open_ = false;
        g_in_use.store(false);
    }
}

Size Terminal::size() const noexcept {
    Size result{kFallbackSize};
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (open_ && (::GetConsoleScreenBufferInfo(g_saved.output, &info) != FALSE)) {
        const std::int32_t columns{static_cast<std::int32_t>(info.srWindow.Right) - info.srWindow.Left + 1};
        const std::int32_t rows{static_cast<std::int32_t>(info.srWindow.Bottom) - info.srWindow.Top + 1};
        if ((columns > 0) && (rows > 0)) {
            result = Size{static_cast<std::uint32_t>(columns), static_cast<std::uint32_t>(rows)};
        }
    }
    return result;
}

TerminalEvent Terminal::wait(const std::chrono::milliseconds timeout) noexcept {
    if (!open_) {
        return TerminalEvent::kQuit;
    }
    const std::chrono::milliseconds clamped{(timeout < std::chrono::milliseconds{0})
                                                ? std::chrono::milliseconds{0}
                                                : ((timeout > kMaxWait) ? kMaxWait : timeout)};
    bool quit{false};
    if (::WaitForSingleObject(g_saved.input, static_cast<DWORD>(clamped.count())) == WAIT_OBJECT_0) {
        quit = read_keys(keys_);
    }
    quit = g_quit.exchange(false) || quit;
    TerminalEvent event{TerminalEvent::kNone};
    const Size now{size()};
    if (quit) {
        event = TerminalEvent::kQuit;
    } else if ((now.columns != last_size_.columns) || (now.rows != last_size_.rows)) {
        event = TerminalEvent::kResize;
    } else {
        // Nothing happened.
    }
    last_size_ = now;
    return event;
}

takt::Status Terminal::write(const std::string_view text) noexcept {
    return open_ ? write_all(text) : takt::Status::kNotRunning;
}

}  // namespace logw
