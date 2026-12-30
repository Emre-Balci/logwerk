/// @file file_dialog.cpp
/// @brief The system's Save dialog: GetSaveFileNameW on Windows, zenity or kdialog on Linux.

#include "file_dialog.hpp"

#include <array>
#include <cstddef>

#if defined(_WIN32)
// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// windows.h first: the others need its types.
#include <cderr.h>  // FNERR_BUFFERTOOSMALL
#include <commdlg.h>
#include <objbase.h>
#else
#include <sys/wait.h>

#include <cstdio>
#endif

namespace logw::gui {
namespace {

/// Room for the chosen path: Windows' long paths and Linux's PATH_MAX both fit.
constexpr std::size_t kMaxPathChars{4096U};

}  // namespace

#if defined(_WIN32)

namespace {

/// @return @p text (NUL-terminated) as UTF-8 in @p out; false if Windows cannot convert it.
bool to_utf8(const wchar_t* const text, std::string& out) noexcept {
    out.clear();
    const int bytes{::WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr)};
    if (bytes <= 1) {
        return false;
    }
    out.resize(static_cast<std::size_t>(bytes));
    const bool ok{::WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), bytes, nullptr, nullptr) == bytes};
    out.resize(ok ? (static_cast<std::size_t>(bytes) - 1U) : 0U);  // without the terminating NUL
    return ok;
}

/// UTF-8 to UTF-16 into @p out (NUL-terminated, at most out.size() - 1 characters); false if it does not fit.
bool to_wide(const std::string& text, std::array<wchar_t, kMaxPathChars>& out) noexcept {
    out.fill(L'\0');
    if (text.empty()) {
        return true;
    }
    const int length{::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(),
                                           static_cast<int>(out.size() - 1U))};
    return length > 0;
}

}  // namespace

takt::Status choose_save_path(const ExportFormat format, const std::string& suggested, std::string& path) noexcept {
    path.clear();
    // No shell here: a single quote in @p suggested is an ordinary character of a Windows file name.
    // The Explorer-style dialog uses the shell, which wants COM on the calling thread; S_FALSE (already
    // initialised) is balanced by CoUninitialize() too.
    const HRESULT com{::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)};
    std::array<wchar_t, kMaxPathChars> buffer{};
    static_cast<void>(to_wide(suggested, buffer));
    const bool csv{format == ExportFormat::kCsv};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = ::GetActiveWindow();  // the GUI's window: the dialog is modal to it
    // Pairs of a name and its patterns, each ending with a NUL; the literal's own NUL ends the list.
    dialog.lpstrFilter =
        csv ? L"CSV files (*.csv)\0*.csv\0All files\0*.*\0" : L"Text files (*.txt)\0*.txt\0All files\0*.*\0";
    dialog.lpstrDefExt = csv ? L"csv" : L"txt";
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrTitle = csv ? L"Export the shown lines as CSV" : L"Export the shown lines as text";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    takt::Status status{takt::Status::kOk};
    if (::GetSaveFileNameW(&dialog) == 0) {
        const DWORD error{::CommDlgExtendedError()};
        if (error == FNERR_BUFFERTOOSMALL) {
            status = takt::Status::kResourceLimit;
        } else if (error != 0U) {
            status = takt::Status::kInvalidArgument;
        } else {
            // 0: the user cancelled.
        }
    } else if (!to_utf8(buffer.data(), path)) {
        status = takt::Status::kInvalidArgument;
    } else {
        // A path.
    }
    if (SUCCEEDED(com)) {
        ::CoUninitialize();
    }
    return status;
}

namespace {

/// The common Open dialog with @p filter (pairs of a name and a pattern, as OPENFILENAMEW wants) and @p title.
takt::Status open_dialog(const wchar_t* const filter, const wchar_t* const title, std::string& path) noexcept {
    path.clear();
    const HRESULT com{::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)};
    std::array<wchar_t, kMaxPathChars> buffer{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = ::GetActiveWindow();
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrTitle = title;
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    takt::Status status{takt::Status::kOk};
    if (::GetOpenFileNameW(&dialog) == 0) {
        const DWORD error{::CommDlgExtendedError()};
        if (error == FNERR_BUFFERTOOSMALL) {
            status = takt::Status::kResourceLimit;
        } else if (error != 0U) {
            status = takt::Status::kInvalidArgument;
        } else {
            // 0: the user cancelled.
        }
    } else if (!to_utf8(buffer.data(), path)) {
        status = takt::Status::kInvalidArgument;
    } else {
        // A path.
    }
    if (SUCCEEDED(com)) {
        ::CoUninitialize();
    }
    return status;
}

}  // namespace

takt::Status choose_program(std::string& path) noexcept {
    return open_dialog(
        L"Programs and scripts (*.exe, *.bat, *.cmd, *.com, *.ps1)\0*.exe;*.bat;*.cmd;*.com;*.ps1\0"
        L"All files\0*.*\0",
        L"Choose a program to run", path);
}

takt::Status choose_file(std::string& path) noexcept {
    return open_dialog(L"All files\0*.*\0", L"Choose a file to copy to the server", path);
}

takt::Status choose_save_file(const std::string& suggested, std::string& path) noexcept {
    path.clear();
    const HRESULT com{::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)};
    std::array<wchar_t, kMaxPathChars> buffer{};
    static_cast<void>(to_wide(suggested, buffer));  // Too long or not UTF-8: the dialog starts empty.
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = ::GetActiveWindow();
    dialog.lpstrFilter = L"All files\0*.*\0";
    dialog.lpstrFile = buffer.data();
    dialog.nMaxFile = static_cast<DWORD>(buffer.size());
    dialog.lpstrTitle = L"Save the server's file as";
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    takt::Status status{takt::Status::kOk};
    if (::GetSaveFileNameW(&dialog) == 0) {
        const DWORD error{::CommDlgExtendedError()};
        if (error == FNERR_BUFFERTOOSMALL) {
            status = takt::Status::kResourceLimit;
        } else if (error != 0U) {
            status = takt::Status::kInvalidArgument;
        } else {
            // 0: the user cancelled.
        }
    } else if (!to_utf8(buffer.data(), path)) {
        status = takt::Status::kInvalidArgument;
    } else {
        // A path.
    }
    if (SUCCEEDED(com)) {
        ::CoUninitialize();
    }
    return status;
}

takt::Status quote_for_shell(const std::string& path, std::string& command) noexcept {
    command.clear();
    // cmd.exe expands %NAME% (and !NAME! with delayed expansion) inside double quotes too, and no escape works
    // there: such a path is refused rather than run as another one.
    if (path.find_first_of("%!") != std::string::npos) {
        return takt::Status::kInvalidArgument;
    }
    const bool needs{path.find_first_of(" &()^;,=") != std::string::npos};
    const std::string quoted{needs ? ("\"" + path + "\"") : path};
    // cmd.exe does not run PowerShell scripts itself: PowerShell does (with the user's execution policy).
    const bool powershell{(path.size() >= 4U) && ((path.compare(path.size() - 4U, 4U, ".ps1") == 0) ||
                                                  (path.compare(path.size() - 4U, 4U, ".PS1") == 0))};
    command = powershell ? ("powershell -NoProfile -File " + quoted) : quoted;
    return takt::Status::kOk;
}

#else

namespace {

/// The exit status of the shell when neither dialog program is installed.
constexpr int kNoDialogProgram{127};

}  // namespace

takt::Status choose_save_path(const ExportFormat format, const std::string& suggested, std::string& path) noexcept {
    path.clear();
    // The suggested name goes into the command inside single quotes: it must not hold one (the GUI makes it from
    // a date, so it never does).
    if (suggested.find('\'') != std::string::npos) {
        return takt::Status::kInvalidArgument;
    }
    const bool csv{format == ExportFormat::kCsv};
    const std::string filter{csv ? "CSV files | *.csv" : "Text files | *.txt"};
    const std::string kde_filter{csv ? "*.csv|CSV files" : "*.txt|Text files"};
    const std::string command{
        "if command -v zenity >/dev/null 2>&1; then "
        "zenity --file-selection --save --confirm-overwrite --title='Export the shown lines' "
        "--filename='" +
        suggested + "' --file-filter='" + filter +
        "' 2>/dev/null; "
        "elif command -v kdialog >/dev/null 2>&1; then "
        "kdialog --title 'Export the shown lines' --getsavefilename '" +
        suggested + "' '" + kde_filter + "' 2>/dev/null; else exit 127; fi"};
    // Deviation (MISRA C++:2023 Rule 21.2.3): popen() runs a shell command, as system() does. The dialog is
    // another program; the command is fixed text of this file and a file name the GUI made (no single quote).
    // Deviation (MISRA C++:2023 Rule 30.0.1): the path comes back on the program's standard output, read with
    // <cstdio> (fread() into a bounded buffer).
    FILE* const pipe{::popen(command.c_str(), "r")};  // NOLINT(cert-env33-c): see above
    if (pipe == nullptr) {
        return takt::Status::kNotSupported;
    }
    std::array<char, kMaxPathChars> buffer{};
    const std::size_t count{std::fread(buffer.data(), 1U, buffer.size(), pipe)};
    // Whatever is left (a path longer than the buffer) is read and dropped, so that the program can end.
    bool too_long{false};
    std::array<char, 256U> rest{};
    for (std::size_t round{0U}; (round < 4096U) && (std::fread(rest.data(), 1U, rest.size(), pipe) > 0U); ++round) {
        too_long = true;
    }
    const int status{::pclose(pipe)};
    if ((status != -1) && WIFEXITED(status) && (WEXITSTATUS(status) == kNoDialogProgram)) {
        return takt::Status::kNotSupported;
    }
    if (too_long || (count == buffer.size())) {
        return takt::Status::kResourceLimit;
    }
    // One line: the path, then a newline. Cancelled: nothing, and an exit status of 1.
    std::size_t length{count};
    while ((length > 0U) && ((buffer[length - 1U] == '\n') || (buffer[length - 1U] == '\r'))) {
        --length;
    }
    path.assign(buffer.data(), length);
    return takt::Status::kOk;
}

namespace {

/// Runs @p command (fixed text of this file: zenity, or else kdialog, choosing a file to open) and reads the path it
/// writes into @p path.
takt::Status open_dialog(const char* const command, std::string& path) noexcept {
    path.clear();
    // Deviation (MISRA C++:2023 Rules 21.2.3 and 30.0.1): as choose_save_path(); the command is fixed text.
    FILE* const pipe{::popen(command, "r")};  // NOLINT(cert-env33-c): fixed text
    if (pipe == nullptr) {
        return takt::Status::kNotSupported;
    }
    std::array<char, kMaxPathChars> buffer{};
    const std::size_t count{std::fread(buffer.data(), 1U, buffer.size(), pipe)};
    bool too_long{false};
    std::array<char, 256U> rest{};
    for (std::size_t round{0U}; (round < 4096U) && (std::fread(rest.data(), 1U, rest.size(), pipe) > 0U); ++round) {
        too_long = true;
    }
    const int status{::pclose(pipe)};
    if ((status != -1) && WIFEXITED(status) && (WEXITSTATUS(status) == kNoDialogProgram)) {
        return takt::Status::kNotSupported;
    }
    if (too_long || (count == buffer.size())) {
        return takt::Status::kResourceLimit;
    }
    std::size_t length{count};
    while ((length > 0U) && ((buffer[length - 1U] == '\n') || (buffer[length - 1U] == '\r'))) {
        --length;
    }
    path.assign(buffer.data(), length);
    return takt::Status::kOk;
}

}  // namespace

takt::Status choose_program(std::string& path) noexcept {
    return open_dialog(
        "if command -v zenity >/dev/null 2>&1; then "
        "zenity --file-selection --title='Choose a program to run' 2>/dev/null; "
        "elif command -v kdialog >/dev/null 2>&1; then "
        "kdialog --title 'Choose a program to run' --getopenfilename . 2>/dev/null; "
        "else exit 127; fi",
        path);
}

takt::Status choose_file(std::string& path) noexcept {
    return open_dialog(
        "if command -v zenity >/dev/null 2>&1; then "
        "zenity --file-selection --title='Choose a file to copy to the server' 2>/dev/null; "
        "elif command -v kdialog >/dev/null 2>&1; then "
        "kdialog --title 'Choose a file to copy to the server' --getopenfilename . 2>/dev/null; "
        "else exit 127; fi",
        path);
}

takt::Status choose_save_file(const std::string& suggested, std::string& path) noexcept {
    // The name goes into the command inside single quotes: only letters, digits and . _ - + of it are kept.
    std::string name{};
    for (const char character : suggested) {
        const bool kept{((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z')) ||
                        ((character >= '0') && (character <= '9')) || (character == '.') || (character == '_') ||
                        (character == '-') || (character == '+')};
        if (kept) {
            name.push_back(character);
        }
    }
    const std::string command{
        "if command -v zenity >/dev/null 2>&1; then "
        "zenity --file-selection --save --confirm-overwrite "
        "--title='Save the server file as' --filename='" +
        name +
        "' 2>/dev/null; "
        "elif command -v kdialog >/dev/null 2>&1; then "
        "kdialog --title 'Save the server file as' --getsavefilename './" +
        name + "' 2>/dev/null; else exit 127; fi"};
    return open_dialog(command.c_str(), path);
}

takt::Status quote_for_shell(const std::string& path, std::string& command) noexcept {
    bool plain{!path.empty()};
    for (const char character : path) {
        const bool safe{((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z')) ||
                        ((character >= '0') && (character <= '9')) || (character == '/') || (character == '.') ||
                        (character == '_') || (character == '-') || (character == '+')};
        plain = plain && safe;
    }
    if (plain) {
        command = path;
        return takt::Status::kOk;
    }
    command = "'";
    for (const char character : path) {
        if (character == '\'') {
            command.append("'\\''");
        } else {
            command.push_back(character);
        }
    }
    command.push_back('\'');
    return takt::Status::kOk;
}

#endif

}  // namespace logw::gui
