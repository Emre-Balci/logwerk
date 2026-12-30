#include <cstddef>
#include <string_view>
#include <vector>

#include "logw/terminal/keys.hpp"
#include "test_framework.hpp"

namespace {

std::vector<logw::Key> decode(const std::string_view bytes) {
    logw::KeyQueue queue{};
    logw::decode_terminal_input(bytes, queue);
    std::vector<logw::Key> keys{};
    logw::Key key{};
    while (queue.pop(key)) {
        keys.push_back(key);
    }
    return keys;
}

}  // namespace

TEST_CASE(keys_text_and_controls) {
    const std::vector<logw::Key> keys{decode("a/\r\n\x7f\b\t\x03\x15\n")};
    REQUIRE(keys.size() == 9U);
    CHECK(keys[0U].code == logw::KeyCode::kText);
    CHECK(keys[0U].chars() == "a");
    CHECK(keys[1U].chars() == "/");
    CHECK(keys[2U].code == logw::KeyCode::kEnter);  // "\r\n" is one Enter.
    CHECK(keys[3U].code == logw::KeyCode::kBackspace);
    CHECK(keys[4U].code == logw::KeyCode::kBackspace);
    CHECK(keys[5U].code == logw::KeyCode::kTab);
    CHECK(keys[6U].code == logw::KeyCode::kInterrupt);
    CHECK(keys[7U].code == logw::KeyCode::kClearLine);
    CHECK(keys[8U].code == logw::KeyCode::kEnter);
}

TEST_CASE(keys_utf8_text) {
    const std::vector<logw::Key> keys{
        decode("\xC3\xA9\xE6\x97\xA5\xF0\x9F\x98\x80\xFF"
               "b")};
    REQUIRE(keys.size() == 4U);  // é, 日, 😀; the stray 0xFF is skipped.
    CHECK(keys[0U].chars() == "\xC3\xA9");
    CHECK(keys[1U].chars() == "\xE6\x97\xA5");
    CHECK(keys[2U].chars() == "\xF0\x9F\x98\x80");
    CHECK(keys[3U].chars() == "b");
    // A C1 control is no text.
    CHECK(decode("\xC2\x85").empty());
}

TEST_CASE(keys_escape_sequences) {
    const std::vector<logw::Key> keys{
        decode("\x1b[A\x1b[B\x1b[C\x1b[D\x1bOH\x1b[F\x1b[5~\x1b[6~\x1b[1~\x1b[4~\x1b[3~\x1b[Z\x1b[1;5A\x1b[15~")};
    REQUIRE(keys.size() == 13U);  // F5 (15~) means nothing.
    CHECK(keys[0U].code == logw::KeyCode::kUp);
    CHECK(keys[1U].code == logw::KeyCode::kDown);
    CHECK(keys[2U].code == logw::KeyCode::kRight);
    CHECK(keys[3U].code == logw::KeyCode::kLeft);
    CHECK(keys[4U].code == logw::KeyCode::kHome);
    CHECK(keys[5U].code == logw::KeyCode::kEnd);
    CHECK(keys[6U].code == logw::KeyCode::kPageUp);
    CHECK(keys[7U].code == logw::KeyCode::kPageDown);
    CHECK(keys[8U].code == logw::KeyCode::kHome);
    CHECK(keys[9U].code == logw::KeyCode::kEnd);
    CHECK(keys[10U].code == logw::KeyCode::kDelete);
    CHECK(keys[11U].code == logw::KeyCode::kBackTab);
    CHECK(keys[12U].code == logw::KeyCode::kUp);  // Ctrl+Up: the parameters after ';' are ignored.
}

TEST_CASE(keys_escape_alone_and_cut_sequences) {
    std::vector<logw::Key> keys{decode("\x1b")};
    REQUIRE(keys.size() == 1U);
    CHECK(keys[0U].code == logw::KeyCode::kEscape);
    keys = decode("\x1bx");  // Alt+x: Escape, then x.
    REQUIRE(keys.size() == 2U);
    CHECK(keys[0U].code == logw::KeyCode::kEscape);
    CHECK(keys[1U].chars() == "x");
    CHECK(decode("\x1b[12").empty());                        // Cut short: skipped.
    CHECK(decode("\x1b[11111111111111111111111A").empty());  // Longer than 16 bytes: skipped to the end.
}

TEST_CASE(keys_queue_is_bounded) {
    logw::KeyQueue queue{};
    for (std::size_t i{0U}; i < logw::KeyQueue::kCapacity; ++i) {
        CHECK(queue.push(logw::make_key(logw::KeyCode::kUp)));
    }
    CHECK(!queue.push(logw::make_key(logw::KeyCode::kDown)));
    CHECK(queue.size() == logw::KeyQueue::kCapacity);
    logw::Key key{};
    CHECK(queue.pop(key));
    CHECK(key.code == logw::KeyCode::kUp);
    CHECK(queue.push(logw::make_key(logw::KeyCode::kDown)));
    CHECK(queue.size() == logw::KeyQueue::kCapacity);
    // A text key without text is not queued.
    queue.clear();
    CHECK(queue.push(logw::text_key(U'\x07')));
    CHECK(queue.size() == 0U);
    CHECK(logw::text_key(U'\xE9').chars() == "\xC3\xA9");
    CHECK(logw::text_key(char32_t{0xD800U}).length == 0U);
}
