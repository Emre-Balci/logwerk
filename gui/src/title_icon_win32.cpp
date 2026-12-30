/// @file title_icon_win32.cpp
/// @brief Windows: a click on the title bar's icon opens a menu with Help, Settings and About logwerk (title_icon.hpp),
///        through a subclass of GLFW's window procedure (SetWindowSubclass, comctl32), which passes every other
///        message on.

// Deviation (MISRA C++:2023 Rule 19.0.2): the Windows and GLFW native headers are configured through macros.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// windows.h first: the others need its types.
#include <commctrl.h>

#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include <atomic>

#include "title_icon.hpp"

namespace logw::gui {
namespace {

constexpr UINT_PTR kSubclassId{0x4C47U};  // "LG"
/// The menus' commands: below 0xF000 (the system's own), with their low 4 bits clear (WM_SYSCOMMAND uses them).
constexpr UINT kHelpCommand{0x0100U};
constexpr UINT kSettingsCommand{0x0110U};
constexpr UINT kAboutCommand{0x0120U};

// Set by the window procedure (the GUI's thread, inside glfwPollEvents()), taken by the frame.
std::atomic<TitleRequest> g_request{TitleRequest::kNone};

void choose(const UINT command) noexcept {
    if (command == kHelpCommand) {
        g_request.store(TitleRequest::kHelp);
    } else if (command == kSettingsCommand) {
        g_request.store(TitleRequest::kSettings);
    } else if (command == kAboutCommand) {
        g_request.store(TitleRequest::kAbout);
    } else {
        // Nothing chosen (the menu was closed).
    }
}

/// logwerk's items, at the end of @p menu.
void append_items(const HMENU menu) noexcept {
    static_cast<void>(::AppendMenuW(menu, MF_STRING, kHelpCommand, L"Help\tF1"));
    static_cast<void>(::AppendMenuW(menu, MF_STRING, kSettingsCommand, L"Settings\tCtrl+,"));
    static_cast<void>(::AppendMenuW(menu, MF_SEPARATOR, 0U, nullptr));
    static_cast<void>(::AppendMenuW(menu, MF_STRING, kAboutCommand, L"About logwerk"));
}

[[nodiscard]] bool is_item(const WPARAM w_param) noexcept {
    const WPARAM command{w_param & 0xFFF0U};
    return (command == kHelpCommand) || (command == kSettingsCommand) || (command == kAboutCommand);
}

/// The icon's menu, under the mouse.
void show_menu(const HWND window) noexcept {
    const HMENU menu{::CreatePopupMenu()};
    if (menu == nullptr) {
        return;
    }
    append_items(menu);
    POINT where{};
    static_cast<void>(::GetCursorPos(&where));
    const BOOL command{::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_LEFTBUTTON, where.x,
                                        where.y, 0, window, nullptr)};
    static_cast<void>(::DestroyMenu(menu));
    choose(static_cast<UINT>(command));
}

LRESULT CALLBACK on_message(const HWND window, const UINT message, const WPARAM w_param, const LPARAM l_param,
                            const UINT_PTR /*id*/, const DWORD_PTR /*data*/) noexcept {
    LRESULT result{0};
    if ((message == WM_NCLBUTTONDOWN) && (w_param == HTSYSMENU)) {
        show_menu(window);  // The icon: logwerk's items instead of the system menu.
    } else if ((message == WM_NCLBUTTONDBLCLK) && (w_param == HTSYSMENU)) {
        // A double click on the icon would close the window: the menu has opened on the first click instead.
    } else if ((message == WM_SYSCOMMAND) && is_item(w_param)) {
        choose(static_cast<UINT>(w_param & 0xFFF0U));  // logwerk's items in the system menu.
    } else {
        result = ::DefSubclassProc(window, message, w_param, l_param);
    }
    return result;
}

}  // namespace

void install_title_icon_help(GLFWwindow* const window) noexcept {
    const HWND handle{::glfwGetWin32Window(window)};
    if (handle == nullptr) {
        return;
    }
    static_cast<void>(::SetWindowSubclass(handle, &on_message, kSubclassId, 0U));
    const HMENU menu{::GetSystemMenu(handle, FALSE)};
    if (menu != nullptr) {
        static_cast<void>(::AppendMenuW(menu, MF_SEPARATOR, 0U, nullptr));
        append_items(menu);
    }
}

void remove_title_icon_help(GLFWwindow* const window) noexcept {
    const HWND handle{::glfwGetWin32Window(window)};
    if (handle != nullptr) {
        static_cast<void>(::RemoveWindowSubclass(handle, &on_message, kSubclassId));
    }
}

TitleRequest take_title_request() noexcept {
    return g_request.exchange(TitleRequest::kNone);
}

}  // namespace logw::gui
