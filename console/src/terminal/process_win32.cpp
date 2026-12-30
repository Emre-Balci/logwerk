// The Windows side of ChildProcess (process.hpp): CreateProcessW() of cmd.exe in a job object, its output into
// an anonymous pipe.

// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>  // Before iphlpapi.h, which uses its types: the blank lines keep this order.

#include <iphlpapi.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "logw/terminal/process.hpp"

namespace logw {
namespace {

bool valid_command(const std::string_view command) noexcept {
    return !command.empty() && (command.size() <= kMaxCommandBytes) &&
           (command.find_first_of(std::string_view{"\0\r\n", 3U}) == std::string_view::npos);
}

/// UTF-8 to UTF-16; false for invalid UTF-8.
bool to_wide(const std::string_view text, std::wstring& wide) noexcept {
    wide.clear();
    if (text.empty()) {
        return true;
    }
    const int size{static_cast<int>(text.size())};
    const int length{::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, nullptr, 0)};
    if (length <= 0) {
        return false;
    }
    wide.resize(static_cast<std::size_t>(length));
    return ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), size, wide.data(), length) == length;
}

/// The shell: %SystemRoot%\System32\cmd.exe (not %COMSPEC%, which anyone can change).
std::wstring shell_path() noexcept {
    std::array<wchar_t, MAX_PATH> directory{};
    const UINT length{::GetSystemDirectoryW(directory.data(), static_cast<UINT>(directory.size()))};
    std::wstring path{};
    if ((length > 0U) && (length < directory.size())) {
        path.assign(directory.data(), length);
        path.append(L"\\cmd.exe");
    }
    return path;
}

void close_handle(HANDLE& handle) noexcept {
    if ((handle != nullptr) && (handle != INVALID_HANDLE_VALUE)) {
        static_cast<void>(::CloseHandle(handle));
    }
    handle = nullptr;
}

HANDLE as_handle(const std::intptr_t value) noexcept {
    // Deviation (MISRA C++:2023 Rule 8.2.6): a HANDLE kept in an integer member, so that the header needs no
    // <windows.h>.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast, performance-no-int-to-ptr)
    return reinterpret_cast<HANDLE>(value);
}

std::intptr_t as_integer(const HANDLE handle) noexcept {
    // Deviation (MISRA C++:2023 Rule 8.2.6): see as_handle().
    return reinterpret_cast<std::intptr_t>(handle);  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
}

}  // namespace

ChildProcess::~ChildProcess() {
    terminate();
    std::int32_t code{0};
    if (wait(kTerminateGrace * 4, code) == takt::Status::kTimeout) {
        // Still not ended (a process that does not die at once): its handles are released anyway; closing the job
        // ends what it holds (JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE).
        const std::lock_guard<std::mutex> lock{mutex_};
        HANDLE process{as_handle(process_)};
        HANDLE job{as_handle(job_)};
        close_handle(process);
        close_handle(job);
        started_ = false;
        process_ = -1;
        job_ = 0;
    }
}

takt::Status ChildProcess::start(const std::string_view command, takt::File& output) noexcept {
    return launch(command, output, nullptr);
}

takt::Status ChildProcess::start(const std::string_view command, takt::File& output, takt::File& input) noexcept {
    if (input.is_open()) {
        return takt::Status::kInvalidArgument;
    }
    return launch(command, output, &input);
}

takt::Status ChildProcess::launch(const std::string_view command, takt::File& output,
                                  takt::File* const input) noexcept {
    if (!valid_command(command) || output.is_open()) {
        return takt::Status::kInvalidArgument;
    }
    if (started()) {
        return takt::Status::kAlreadyRunning;
    }
    std::wstring wide_command{};
    const std::wstring shell{shell_path()};
    if (!to_wide(command, wide_command) || shell.empty()) {
        return takt::Status::kInvalidArgument;
    }
    // cmd.exe /d (no AutoRun) /s /c "command": /s keeps the quotes' contents exactly as given.
    std::wstring line{L"cmd.exe /d /s /c \""};
    line.append(wide_command);
    line.append(L"\"");
    std::vector<wchar_t> mutable_line(line.begin(), line.end());
    mutable_line.push_back(L'\0');

    SECURITY_ATTRIBUTES inherit{};
    inherit.nLength = sizeof(inherit);
    inherit.bInheritHandle = TRUE;
    HANDLE read_end{nullptr};
    HANDLE write_end{nullptr};
    if (::CreatePipe(&read_end, &write_end, &inherit, 0U) == FALSE) {
        return takt::Status::kSystemError;
    }
    static_cast<void>(::SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0U));
    // The standard input: a pipe whose write end the caller keeps (not inherited), or NUL.
    HANDLE input_write{nullptr};
    HANDLE null_input{nullptr};
    if (input != nullptr) {
        if (::CreatePipe(&null_input, &input_write, &inherit, 0U) == FALSE) {
            close_handle(read_end);
            close_handle(write_end);
            return takt::Status::kSystemError;
        }
        static_cast<void>(::SetHandleInformation(input_write, HANDLE_FLAG_INHERIT, 0U));
    } else {
        null_input = ::CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    HANDLE job{::CreateJobObjectW(nullptr, nullptr)};
    if (job != nullptr) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        static_cast<void>(::SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)));
    }

    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = null_input;
    startup.StartupInfo.hStdOutput = write_end;
    startup.StartupInfo.hStdError = write_end;
    // Only this command's own two ends are inherited, not every inheritable handle of this program: a command started
    // while another runs must not hold the other's pipe open (its reader would never see the end).
    std::array<HANDLE, 2U> inherited{{null_input, write_end}};
    const DWORD inherited_count{(null_input != nullptr) && (null_input != INVALID_HANDLE_VALUE) ? 2U : 1U};
    if (inherited_count == 1U) {
        inherited[0U] = write_end;
    }
    SIZE_T attributes_size{0U};
    static_cast<void>(::InitializeProcThreadAttributeList(nullptr, 1U, 0U, &attributes_size));
    std::vector<std::uint8_t> attributes_memory(attributes_size, 0U);
    // Deviation (MISRA C++:2023 Rule 8.2.5): the attribute list is opaque memory the system lays out.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    auto* const attributes{reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes_memory.data())};
    const bool listed{(attributes_size > 0U) &&
                      (::InitializeProcThreadAttributeList(attributes, 1U, 0U, &attributes_size) != FALSE) &&
                      (::UpdateProcThreadAttribute(attributes, 0U, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited.data(),
                                                   inherited_count * sizeof(HANDLE), nullptr, nullptr) != FALSE)};
    if (listed) {
        startup.lpAttributeList = attributes;
    }
    PROCESS_INFORMATION info{};
    // Suspended until it is in the job, so that nothing it starts escapes the job; no console window of its own.
    const DWORD flags{CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT |
                      (listed ? EXTENDED_STARTUPINFO_PRESENT : 0U)};
    const BOOL created{::CreateProcessW(shell.c_str(), mutable_line.data(), nullptr, nullptr, TRUE, flags, nullptr,
                                        nullptr, &startup.StartupInfo, &info)};
    if (listed) {
        ::DeleteProcThreadAttributeList(attributes);
    }
    close_handle(write_end);
    close_handle(null_input);
    if (created == FALSE) {
        close_handle(read_end);
        close_handle(input_write);
        close_handle(job);
        return takt::Status::kSystemError;
    }
    if (job != nullptr) {
        static_cast<void>(::AssignProcessToJobObject(job, info.hProcess));
    }
    static_cast<void>(::ResumeThread(info.hThread));
    close_handle(info.hThread);

    takt::Status adopted{output.adopt(read_end)};
    if (!takt::is_ok(adopted)) {
        close_handle(read_end);
    }
    if (input != nullptr) {
        const takt::Status kept{input->adopt(input_write)};
        if (!takt::is_ok(kept)) {
            close_handle(input_write);
            adopted = takt::is_ok(adopted) ? kept : adopted;
        }
    }
    const std::lock_guard<std::mutex> lock{mutex_};
    started_ = true;
    process_ = as_integer(info.hProcess);
    job_ = as_integer(job);
    return adopted;
}

void ChildProcess::terminate(const bool force) noexcept {
    static_cast<void>(force);  // A job is always ended at once.
    const std::lock_guard<std::mutex> lock{mutex_};
    if (started_) {
        const HANDLE job{as_handle(job_)};
        if (job != nullptr) {
            static_cast<void>(::TerminateJobObject(job, 1U));
        } else {
            static_cast<void>(::TerminateProcess(as_handle(process_), 1U));
        }
    }
}

takt::Status ChildProcess::wait(const std::chrono::milliseconds timeout, std::int32_t& exit_code) noexcept {
    HANDLE process{nullptr};
    {
        const std::lock_guard<std::mutex> lock{mutex_};
        if (!started_) {
            return takt::Status::kNotRunning;
        }
        process = as_handle(process_);
    }
    const std::int64_t milliseconds{timeout.count()};
    const DWORD wait_ms{(milliseconds <= 0)
                            ? 0U
                            : ((milliseconds >= 0x7FFFFFFF) ? DWORD{0x7FFFFFFF} : static_cast<DWORD>(milliseconds))};
    if (::WaitForSingleObject(process, wait_ms) != WAIT_OBJECT_0) {
        return takt::Status::kTimeout;
    }
    DWORD code{0U};
    static_cast<void>(::GetExitCodeProcess(process, &code));
    exit_code = static_cast<std::int32_t>(code);
    const std::lock_guard<std::mutex> lock{mutex_};
    close_handle(process);
    HANDLE job{as_handle(job_)};
    close_handle(job);  // KILL_ON_JOB_CLOSE ends what the command left running.
    started_ = false;
    process_ = -1;
    job_ = 0;
    return takt::Status::kOk;
}

bool ChildProcess::owns_connection(const std::uint16_t client_port, const std::uint16_t server_port) const noexcept {
    const std::lock_guard<std::mutex> lock{mutex_};  // The handles stay valid while it looks.
    if (!started_) {
        return false;
    }
    // The table of IPv4 connections with their owners' process ids. It may grow between the two calls: tried again.
    std::vector<std::uint8_t> table{};
    DWORD size{65536U};  // The call says how much it needs when this is too little.
    DWORD result{ERROR_INSUFFICIENT_BUFFER};
    // Bounded: at most 4 tries; the table is at most 16 MiB.
    for (std::uint32_t tries{0U}; (tries < 4U) && (result == ERROR_INSUFFICIENT_BUFFER); ++tries) {
        if (size > (16U * 1024U * 1024U)) {
            return false;
        }
        table.assign(size, 0U);
        result = ::GetExtendedTcpTable(table.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_CONNECTIONS, 0U);
    }
    if ((result != NO_ERROR) || (table.size() < sizeof(DWORD))) {
        return false;
    }
    // Deviation (MISRA C++:2023 Rule 8.2.5): the system lays the table out in the bytes it was given.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    const auto* const rows{reinterpret_cast<const MIB_TCPTABLE_OWNER_PID*>(table.data())};
    const std::size_t room{(table.size() - offsetof(MIB_TCPTABLE_OWNER_PID, table)) / sizeof(MIB_TCPROW_OWNER_PID)};
    const std::size_t count{std::min<std::size_t>(rows->dwNumEntries, room)};
    const DWORD loopback{htonl(INADDR_LOOPBACK)};
    DWORD owner{0U};
    bool found{false};
    for (std::size_t i{0U}; (i < count) && !found; ++i) {
        // NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-constant-array-index): within dwNumEntries and the buffer.
        const MIB_TCPROW_OWNER_PID& row{rows->table[i]};
        // The ports are in network order in the low 16 bits.
        const auto local_port{ntohs(static_cast<u_short>(row.dwLocalPort & 0xFFFFU))};
        const auto remote_port{ntohs(static_cast<u_short>(row.dwRemotePort & 0xFFFFU))};
        found = (row.dwLocalAddr == loopback) && (row.dwRemoteAddr == loopback) && (local_port == client_port) &&
                (remote_port == server_port);
        owner = row.dwOwningPid;
    }
    if (!found || (owner == 0U)) {
        return false;
    }
    const HANDLE job{as_handle(job_)};
    if (job == nullptr) {
        return ::GetProcessId(as_handle(process_)) == owner;
    }
    HANDLE process{::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, owner)};
    if (process == nullptr) {
        return false;
    }
    BOOL in_job{FALSE};
    const bool asked{::IsProcessInJob(process, job, &in_job) != FALSE};
    close_handle(process);
    return asked && (in_job != FALSE);
}

}  // namespace logw
