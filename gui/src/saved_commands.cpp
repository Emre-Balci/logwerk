/// @file saved_commands.cpp
/// @brief The lists of the Command fields: see saved_commands.hpp.

#include "saved_commands.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "logw/terminal/gui_config.hpp"
#include "logw/terminal/process.hpp"
#include "settings_window.hpp"
#include "takt/file/file.hpp"

namespace logw::gui {
namespace {

std::size_t index_of(const CommandTab tab) noexcept {
    return (tab == CommandTab::kLocal) ? 0U : 1U;
}

/// Adds @p command to @p list unless it is there or the list is full.
void add(std::vector<SavedCommand>& list, const std::string& command, const bool kept) noexcept {
    bool listed{false};
    for (const SavedCommand& entry : list) {
        listed = listed || (entry.command == command);
    }
    if (!listed && !command.empty() && (list.size() < kMaxSavedCommands)) {
        list.push_back(SavedCommand{command, kept});
    }
}

/// @p text without the spaces and tabs at either end.
std::string trimmed(const std::string& text) noexcept {
    const std::size_t first{text.find_first_not_of(" \t")};
    if (first == std::string::npos) {
        return std::string{};
    }
    const std::size_t last{text.find_last_not_of(" \t")};
    return text.substr(first, last - first + 1U);
}

}  // namespace

std::string saved_commands_path() noexcept {
    const std::string directory{user_settings_directory()};
    return directory.empty() ? std::string{} : (directory + "/" + std::string{kSavedCommandsFile});
}

takt::Status CommandLists::load(const std::vector<std::string>& local, const std::vector<std::string>& ssh,
                                const std::string& path) noexcept {
    lists_ = std::array<std::vector<SavedCommand>, 2U>{};
    path_ = path;
    for (const std::string& command : local) {
        add(lists_[0U], command, false);
    }
    for (const std::string& command : ssh) {
        add(lists_[1U], command, false);
    }
    takt::Status status{takt::Status::kOk};
    const takt::Result<bool> exists{takt::file_exists(path.c_str())};
    if (!path.empty() && exists.has_value() && exists.value()) {
        GuiConfig file{};
        std::size_t line{0U};
        status = load_gui_config(path.c_str(), file, line);
        if (takt::is_ok(status)) {
            for (const std::string& command : file.local_saved) {
                add(lists_[0U], command, true);
            }
            for (const std::string& command : file.ssh_saved) {
                add(lists_[1U], command, true);
            }
        }
    }
    return status;
}

const std::vector<SavedCommand>& CommandLists::list(const CommandTab tab) const noexcept {
    return lists_[index_of(tab)];
}

const SavedCommand* CommandLists::find(const CommandTab tab, const std::string& command) const noexcept {
    const SavedCommand* found{nullptr};
    for (const SavedCommand& entry : lists_[index_of(tab)]) {
        if ((found == nullptr) && (entry.command == command)) {
            found = &entry;
        }
    }
    return found;
}

takt::Status CommandLists::save(const CommandTab tab, const std::string& command) noexcept {
    const std::string text{trimmed(command)};
    if (text.empty() || (text.find_first_of(std::string_view{"\r\n\0", 3U}) != std::string::npos)) {
        return takt::Status::kInvalidArgument;
    }
    if (text.size() > kMaxCommandBytes) {
        return takt::Status::kResourceLimit;
    }
    if (find(tab, text) != nullptr) {
        return takt::Status::kAlreadyExists;
    }
    if (lists_[index_of(tab)].size() >= kMaxSavedCommands) {
        return takt::Status::kResourceLimit;
    }
    if (path_.empty()) {
        return takt::Status::kNotFound;
    }
    std::array<std::vector<SavedCommand>, 2U> changed{lists_};
    changed[index_of(tab)].push_back(SavedCommand{text, true});
    const takt::Status status{write(changed)};
    if (takt::is_ok(status)) {
        lists_ = std::move(changed);
    }
    return status;
}

takt::Status CommandLists::remove(const CommandTab tab, const std::string& command) noexcept {
    const SavedCommand* const entry{find(tab, command)};
    if ((entry == nullptr) || !entry->kept) {
        return takt::Status::kNotFound;
    }
    std::array<std::vector<SavedCommand>, 2U> changed{lists_};
    std::vector<SavedCommand>& list{changed[index_of(tab)]};
    std::vector<SavedCommand> kept{};
    for (SavedCommand& item : list) {
        if (item.command != command) {
            kept.push_back(std::move(item));
        }
    }
    list = std::move(kept);
    const takt::Status status{write(changed)};
    if (takt::is_ok(status)) {
        lists_ = std::move(changed);
    }
    return status;
}

const std::string& CommandLists::path() const noexcept {
    return path_;
}

takt::Status CommandLists::write(const std::array<std::vector<SavedCommand>, 2U>& lists) const noexcept {
    // Only the commands saved in the window: the others stay where they came from.
    std::array<std::vector<std::string>, 2U> kept{};
    for (std::size_t i{0U}; i < lists.size(); ++i) {
        for (const SavedCommand& entry : lists[i]) {
            if (entry.kept) {
                kept[i].push_back(entry.command);
            }
        }
    }
    return save_saved_commands(path_.c_str(), kept[0U], kept[1U]);
}

}  // namespace logw::gui
