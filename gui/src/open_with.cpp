/// @file open_with.cpp
/// @brief Opens a file in another program: ShellExecuteExW on Windows, /bin/sh in the background on POSIX.

#include "open_with.hpp"

#include <cstddef>

#include "logw/terminal/editors.hpp"

#if defined(_WIN32)
// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// windows.h first: the others need its types.
#include <objbase.h>
#include <shellapi.h>
#else
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <cerrno>

// Deviation (MISRA C++:2023 Rule 6.0.3): POSIX declares the environment as this global, which posix_spawn() takes.
extern char** environ;  // NOLINT(readability-redundant-declaration)
#endif

namespace logw::gui {

#if defined(_WIN32)

namespace {

/// @p text (UTF-8) as UTF-16 in @p out; false when Windows cannot convert it.
bool to_wide(const std::string& text, std::wstring& out) noexcept {
    out.clear();
    if (text.empty()) {
        return true;
    }
    const int length{
        ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0)};
    if (length <= 0) {
        return false;
    }
    out.resize(static_cast<std::size_t>(length));
    return ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), out.data(),
                                 length) == length;
}

}  // namespace

takt::Status open_with(const std::string& program, const std::string& file) noexcept {
    if (program.empty() || file.empty()) {
        return takt::Status::kInvalidArgument;
    }
    const bool system{program == kSystemEditor};
    std::wstring wide_file{};
    std::wstring wide_program{};
    if (!to_wide(file, wide_file) || (!system && !to_wide(program, wide_program))) {
        return takt::Status::kInvalidArgument;
    }
    // Windows' own separators: logwerk joins its paths with '/', which not every program takes.
    for (wchar_t& character : wide_file) {
        if (character == L'/') {
            character = L'\\';
        }
    }
    // The file as the program's one argument: a Windows path holds no double quote.
    const std::wstring parameters{L"\"" + wide_file + L"\""};
    const HRESULT com{::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)};
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    // The system's application: with none for the file, Windows asks which one (its own dialog). A program that
    // cannot start: no message box of Windows, the window says why.
    info.fMask = SEE_MASK_NOASYNC | (system ? 0U : static_cast<ULONG>(SEE_MASK_FLAG_NO_UI));
    info.hwnd = ::GetActiveWindow();
    info.lpVerb = nullptr;
    info.lpFile = system ? wide_file.c_str() : wide_program.c_str();
    info.lpParameters = system ? nullptr : parameters.c_str();
    info.nShow = SW_SHOWNORMAL;
    takt::Status status{takt::Status::kOk};
    if (::ShellExecuteExW(&info) == FALSE) {
        const DWORD error{::GetLastError()};
        if ((error == ERROR_FILE_NOT_FOUND) || (error == ERROR_PATH_NOT_FOUND)) {
            status = takt::Status::kNotFound;
        } else if (error == ERROR_NO_ASSOCIATION) {
            status = takt::Status::kNotSupported;
        } else {
            status = takt::Status::kInvalidArgument;
        }
    }
    if (SUCCEEDED(com)) {
        ::CoUninitialize();
    }
    return status;
}

#else

namespace {

/// The shell's exit status when the program is not found (as the shell's own).
constexpr int kNotFoundExit{127};

}  // namespace

takt::Status open_with(const std::string& program, const std::string& file) noexcept {
    if (program.empty() || file.empty()) {
        return takt::Status::kInvalidArgument;
    }
    const bool system{program == kSystemEditor};
    // The program and the file reach the script as its $0 and $1, never as its text: nothing in them is run by the
    // shell. The shell checks that the program is there, starts it in the background and ends.
    const std::string script{
        "command -v \"$0\" >/dev/null 2>&1 || exit 127; "
        "\"$0\" \"$1\" </dev/null >/dev/null 2>&1 &"};
    std::string shell{"/bin/sh"};
    std::string dash_c{"-c"};
    std::string script_text{script};
    std::string command{system ? std::string{"xdg-open"} : program};
    std::string argument{file};
    // Deviation (MISRA C++:2023 Rule 8.2.3): posix_spawn() takes char* const argv[] of its era; it does not change
    // the strings.
    char* const argv[]{shell.data(), dash_c.data(), script_text.data(), command.data(), argument.data(), nullptr};
    posix_spawnattr_t attributes{};
    if (::posix_spawnattr_init(&attributes) != 0) {
        return takt::Status::kInvalidArgument;
    }
#if defined(POSIX_SPAWN_SETSID)
    // A session of its own: the program does not end with logwerk's terminal.
    static_cast<void>(::posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID));
#endif
    pid_t child{0};
    const int spawned{::posix_spawn(&child, shell.c_str(), nullptr, &attributes, argv, environ)};
    static_cast<void>(::posix_spawnattr_destroy(&attributes));
    if (spawned != 0) {
        return takt::Status::kInvalidArgument;
    }
    // The shell ends at once (the program runs on in the background): its exit status says whether it was found.
    int status{0};
    pid_t waited{-1};
    for (std::size_t round{0U}; round < 64U; ++round) {
        waited = ::waitpid(child, &status, 0);
        if ((waited != -1) || (errno != EINTR)) {
            break;
        }
    }
    if (waited != child) {
        return takt::Status::kInvalidArgument;
    }
    if (WIFEXITED(status) && (WEXITSTATUS(status) == kNotFoundExit)) {
        return takt::Status::kNotFound;
    }
    return (WIFEXITED(status) && (WEXITSTATUS(status) == 0)) ? takt::Status::kOk : takt::Status::kInvalidArgument;
}

#endif

}  // namespace logw::gui
