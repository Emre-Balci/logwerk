/// @file editors.cpp
/// @brief The editors file of "Edit file" > "Open with": its text to a list and back.

#include "logw/terminal/editors.hpp"

#include <algorithm>

namespace logw {
namespace {

constexpr std::string_view kEditorKey{"editor="};
constexpr std::string_view kDefaultKey{"default="};

[[nodiscard]] bool valid_program(const std::string_view program) noexcept {
    return !program.empty() && (program.size() <= kMaxEditorBytes) &&
           (program.find_first_of("\r\n") == std::string_view::npos);
}

[[nodiscard]] bool starts_with(const std::string_view text, const std::string_view prefix) noexcept {
    return (text.size() >= prefix.size()) && (text.compare(0U, prefix.size(), prefix) == 0);
}

}  // namespace

takt::Status parse_editors(const std::string_view text, EditorList& list) noexcept {
    list = EditorList{};
    if (text.size() > kMaxEditorsFileBytes) {
        return takt::Status::kResourceLimit;
    }
    std::size_t start{0U};
    // Each round takes one line and moves past it: at most one round per byte, and one more.
    for (std::size_t round{0U}; (round <= text.size()) && (start < text.size()); ++round) {
        std::size_t end{text.find('\n', start)};
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line{text.substr(start, end - start)};
        start = end + 1U;
        if (!line.empty() && (line.back() == '\r')) {
            line.remove_suffix(1U);
        }
        if (starts_with(line, kDefaultKey)) {
            const std::string_view program{line.substr(kDefaultKey.size())};
            if (program.empty()) {
                list.default_program.clear();
            } else if (valid_program(program)) {
                list.default_program.assign(program);
            } else {
                // Too long: the default stays as it was.
            }
        } else if (starts_with(line, kEditorKey)) {
            const std::string_view program{line.substr(kEditorKey.size())};
            const bool listed{std::find(list.programs.begin(), list.programs.end(), program) != list.programs.end()};
            if (valid_program(program) && !listed && (list.programs.size() < kMaxEditors)) {
                list.programs.emplace_back(program);
            }
        } else {
            // A comment, an empty line or another key.
        }
    }
    return takt::Status::kOk;
}

std::string format_editors(const EditorList& list) noexcept {
    std::string text{"# The editors of Edit file > Open with (logwerk writes this file).\n"};
    if (!list.default_program.empty()) {
        text += std::string{kDefaultKey} + list.default_program + "\n";
    }
    for (const std::string& program : list.programs) {
        text += std::string{kEditorKey} + program + "\n";
    }
    return text;
}

takt::Status remember_editor(EditorList& list, const std::string_view program) noexcept {
    if (program.size() > kMaxEditorBytes) {
        return takt::Status::kResourceLimit;
    }
    if (!valid_program(program)) {
        return takt::Status::kInvalidArgument;
    }
    const auto listed{std::find(list.programs.begin(), list.programs.end(), program)};
    if (listed != list.programs.end()) {
        static_cast<void>(list.programs.erase(listed));
    }
    static_cast<void>(list.programs.emplace(list.programs.begin(), program));
    if (list.programs.size() > kMaxEditors) {
        list.programs.resize(kMaxEditors);
    }
    return takt::Status::kOk;
}

std::string editor_label(const std::string_view program) noexcept {
    if (program == kSystemEditor) {
        return std::string{"System default app"};
    }
    std::string_view name{program};
    const std::size_t separator{name.find_last_of("/\\")};
    if (separator != std::string_view::npos) {
        name.remove_prefix(separator + 1U);
    }
    const std::size_t dot{name.rfind('.')};
    if ((dot != std::string_view::npos) && (dot > 0U) && ((name.size() - dot) >= 2U) && ((name.size() - dot) <= 5U)) {
        const std::string_view extension{name.substr(dot + 1U)};
        const bool letters{std::all_of(extension.begin(), extension.end(), [](const char character) noexcept {
            return ((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z')) ||
                   ((character >= '0') && (character <= '9'));
        })};
        if (letters) {
            name = name.substr(0U, dot);
        }
    }
    return name.empty() ? std::string{program} : std::string{name};
}

}  // namespace logw
