// The editors of "Edit file" > "Open with": the editors file's text, the list, and the names shown.
#include <string>

#include "logw/terminal/editors.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

TEST_CASE(editors_file_round_trip) {
    logw::EditorList list{};
    CHECK(logw::remember_editor(list, "/usr/bin/gedit") == takt::Status::kOk);
    CHECK(logw::remember_editor(list, "C:\\Program Files\\Notepad++\\notepad++.exe") == takt::Status::kOk);
    list.default_program = "system";
    const std::string text{logw::format_editors(list)};
    logw::EditorList read{};
    CHECK(logw::parse_editors(text, read) == takt::Status::kOk);
    CHECK(read.default_program == "system");
    CHECK(read.programs.size() == 2U);
    CHECK(read.programs.at(0U) == "C:\\Program Files\\Notepad++\\notepad++.exe");
    CHECK(read.programs.at(1U) == "/usr/bin/gedit");
}

TEST_CASE(editors_file_skips_what_it_cannot_use) {
    logw::EditorList list{};
    CHECK(logw::parse_editors("# a comment\r\neditor=code\r\neditor=\neditor=code\nother=1\ndefault=vi\ndefault=\n",
                              list) == takt::Status::kOk);
    CHECK(list.programs.size() == 1U);
    CHECK(list.programs.at(0U) == "code");
    CHECK(list.default_program.empty());  // The last default= line: empty, so none.
    CHECK(logw::parse_editors(std::string(logw::kMaxEditorsFileBytes + 1U, 'x'), list) == takt::Status::kResourceLimit);
    CHECK(list.programs.empty());
}

TEST_CASE(remember_editor_moves_to_the_front_and_keeps_a_bound) {
    logw::EditorList list{};
    for (std::size_t index{0U}; index < (logw::kMaxEditors + 2U); ++index) {
        CHECK(logw::remember_editor(list, "editor" + std::to_string(index)) == takt::Status::kOk);
    }
    CHECK(list.programs.size() == logw::kMaxEditors);
    CHECK(list.programs.at(0U) == "editor9");
    CHECK(logw::remember_editor(list, "editor5") == takt::Status::kOk);
    CHECK(list.programs.size() == logw::kMaxEditors);
    CHECK(list.programs.at(0U) == "editor5");
    CHECK(list.programs.at(1U) == "editor9");
    CHECK(logw::remember_editor(list, "") == takt::Status::kInvalidArgument);
    CHECK(logw::remember_editor(list, "a\nb") == takt::Status::kInvalidArgument);
    CHECK(logw::remember_editor(list, std::string(logw::kMaxEditorBytes + 1U, 'x')) == takt::Status::kResourceLimit);
    CHECK(list.programs.at(0U) == "editor5");
}

TEST_CASE(editor_label_is_the_program_name) {
    CHECK(logw::editor_label("system") == "System default app");
    CHECK(logw::editor_label("C:\\Tools\\Notepad++.exe") == "Notepad++");
    CHECK(logw::editor_label("/usr/bin/gedit") == "gedit");
    CHECK(logw::editor_label("notepad.exe") == "notepad");
    CHECK(logw::editor_label("/opt/tools/my.editor") == "my.editor");  // Not an extension: six letters.
    CHECK(logw::editor_label("code") == "code");
}
