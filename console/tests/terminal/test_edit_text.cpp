// to_edit_text() and from_edit_text(): a file's bytes as text to edit, and back.
#include <string>
#include <string_view>

#include "logw/terminal/edit_text.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

/// to_edit_text(), then from_edit_text() with what it found: the bytes again when nothing was edited.
std::string round_trip(const std::string_view bytes) {
    std::string text{};
    logw::EditFormat format{};
    if (!takt::is_ok(logw::to_edit_text(bytes, text, format))) {
        return std::string{"(refused)"};
    }
    return logw::from_edit_text(text, format);
}

}  // namespace

TEST_CASE(edit_text_keeps_lf_lines) {
    std::string text{};
    logw::EditFormat format{};
    CHECK(logw::to_edit_text("a = 1\nb = 2\n", text, format) == takt::Status::kOk);
    CHECK(text == "a = 1\nb = 2\n");
    CHECK(!format.crlf);
    CHECK(!format.bom);
    CHECK(logw::from_edit_text("a = 1\nb = 3\n", format) == "a = 1\nb = 3\n");
}

TEST_CASE(edit_text_crlf_lines_come_back) {
    std::string text{};
    logw::EditFormat format{};
    CHECK(logw::to_edit_text("a\r\nb\r\nlast", text, format) == takt::Status::kOk);
    CHECK(text == "a\nb\nlast");
    CHECK(format.crlf);
    // A line added while editing gets "\r\n" too; one that has its '\r' already keeps one.
    CHECK(logw::from_edit_text("a\nnew\nb\nlast\n", format) == "a\r\nnew\r\nb\r\nlast\r\n");
    CHECK(logw::from_edit_text("x\r\ny", format) == "x\r\ny");
    CHECK(round_trip("a\r\nb\r\n") == "a\r\nb\r\n");
}

TEST_CASE(edit_text_mixed_line_ends_are_left) {
    std::string text{};
    logw::EditFormat format{};
    CHECK(logw::to_edit_text("a\r\nb\nc\r\n", text, format) == takt::Status::kOk);
    CHECK(text == "a\r\nb\nc\r\n");
    CHECK(!format.crlf);
    CHECK(round_trip("a\r\nb\nc\r\n") == "a\r\nb\nc\r\n");
    // A lone '\r' is not a line end: a file without '\n' has no CRLF lines.
    CHECK(logw::to_edit_text("a\rb", text, format) == takt::Status::kOk);
    CHECK(!format.crlf);
    CHECK(text == "a\rb");
}

TEST_CASE(edit_text_byte_order_mark) {
    std::string text{};
    logw::EditFormat format{};
    CHECK(logw::to_edit_text("\xEF\xBB\xBFkey=v\r\n", text, format) == takt::Status::kOk);
    CHECK(text == "key=v\n");
    CHECK(format.bom);
    CHECK(format.crlf);
    CHECK(logw::from_edit_text("key=w\n", format) == "\xEF\xBB\xBFkey=w\r\n");
}

TEST_CASE(edit_text_utf8_and_empty) {
    std::string text{"old"};
    logw::EditFormat format{};
    CHECK(logw::to_edit_text("", text, format) == takt::Status::kOk);
    CHECK(text.empty());
    CHECK(logw::from_edit_text("", format).empty());
    // Turkish letters, a tab, and U+FFFD written in the file itself are text.
    CHECK(logw::to_edit_text("\xC4\x9F\xC3\xBC\t\xEF\xBF\xBD\n", text, format) == takt::Status::kOk);
    CHECK(text == "\xC4\x9F\xC3\xBC\t\xEF\xBF\xBD\n");
}

TEST_CASE(edit_text_refuses_what_is_not_text) {
    std::string text{"old"};
    logw::EditFormat format{};
    CHECK(logw::to_edit_text(std::string_view{"a\0b", 3U}, text, format) == takt::Status::kInvalidArgument);
    CHECK(text.empty());
    CHECK(logw::to_edit_text("caf\xE9", text, format) == takt::Status::kInvalidArgument);       // Latin-1 é.
    CHECK(logw::to_edit_text("\xC0\xAF", text, format) == takt::Status::kInvalidArgument);      // Overlong '/'.
    CHECK(logw::to_edit_text("\xED\xA0\x80", text, format) == takt::Status::kInvalidArgument);  // A surrogate.
    CHECK(logw::to_edit_text("\xE2\x82", text, format) == takt::Status::kInvalidArgument);      // Cut short.
}

TEST_CASE(edit_text_size_limit) {
    std::string text{};
    logw::EditFormat format{};
    const std::string largest(logw::kMaxEditBytes, 'a');
    CHECK(logw::to_edit_text(largest, text, format) == takt::Status::kOk);
    CHECK(text.size() == logw::kMaxEditBytes);
    CHECK(logw::to_edit_text(largest + "b", text, format) == takt::Status::kResourceLimit);
    CHECK(text.empty());
}
