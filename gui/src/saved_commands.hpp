/// @file saved_commands.hpp
/// @brief The lists of the Command fields of "Run a command": one for "On this machine", one for "Over SSH". They
///        start with the commands of the command line (--local-saved-command, --ssh-saved-command) and of the
///        settings file (local.saved-command, ssh.saved-command), then those saved in the window (Save), which are
///        kept in commands.conf in the user's settings folder (gui_config.hpp, kSavedCommandsFile).

#ifndef LOGW_GUI_SAVED_COMMANDS_HPP
#define LOGW_GUI_SAVED_COMMANDS_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "takt/core/status.hpp"

namespace logw::gui {

enum class CommandTab : std::uint8_t {
    kLocal,  ///< "On this machine".
    kSsh,    ///< "Over SSH".
};

struct SavedCommand final {
    std::string command{};
    /// Saved in the window (in commands.conf): Remove takes it out. Otherwise it came from the command line or the
    /// settings file and stays for this run.
    bool kept{false};
};

class CommandLists final {
public:
    /// The lists at start: @p local and @p ssh first (the command line's, then the settings file's), then the
    /// commands of the commands file @p path ("" for none; a missing file is no error), a command already listed
    /// not again, at most kMaxSavedCommands a list.
    /// @return kOk; load_gui_config()'s errors for the commands file (its commands are then not listed).
    [[nodiscard]] takt::Status load(const std::vector<std::string>& local, const std::vector<std::string>& ssh,
                                    const std::string& path) noexcept;

    [[nodiscard]] const std::vector<SavedCommand>& list(CommandTab tab) const noexcept;

    /// The entry of @p command in @p tab's list, or nullptr.
    [[nodiscard]] const SavedCommand* find(CommandTab tab, const std::string& command) const noexcept;

    /// Adds @p command (its spaces at either end removed) to @p tab's list and to the commands file, which is
    /// written again.
    /// @return kOk; kAlreadyExists when it is listed; kInvalidArgument for an empty command or one with a line
    ///         break; kResourceLimit for a longer command or a full list; kNotFound when there is no settings folder;
    ///         the file's errors (the list is then left as it was).
    [[nodiscard]] takt::Status save(CommandTab tab, const std::string& command) noexcept;

    /// Removes @p command, saved in the window, from @p tab's list and from the commands file.
    /// @return kOk; kNotFound when it is not a kept command; the file's errors (the list is then left as it was).
    [[nodiscard]] takt::Status remove(CommandTab tab, const std::string& command) noexcept;

    /// The commands file ("" when there is no settings folder).
    [[nodiscard]] const std::string& path() const noexcept;

private:
    [[nodiscard]] takt::Status write(const std::array<std::vector<SavedCommand>, 2U>& lists) const noexcept;

    std::array<std::vector<SavedCommand>, 2U> lists_{};
    std::string path_{};
};

/// Where Save keeps the commands: "<settings folder>/commands.conf", or "" when the folder is not known.
[[nodiscard]] std::string saved_commands_path() noexcept;

}  // namespace logw::gui

#endif  // LOGW_GUI_SAVED_COMMANDS_HPP
