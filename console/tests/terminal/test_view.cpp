#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "logw/level/level.hpp"
#include "logw/log/autosave.hpp"
#include "logw/log/inbox.hpp"
#include "logw/log/store.hpp"
#include "logw/log/wall_clock.hpp"
#include "logw/terminal/view.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/status.hpp"
#include "takt/file/whole_file.hpp"
#include "temp_directory.hpp"
#include "test_framework.hpp"

namespace {

/// The file's whole text ("" when it cannot be read; at most 64 KiB).
std::string file_text(const std::string& path) {
    std::vector<std::uint8_t> buffer(65536U);
    const takt::Result<std::size_t> count{
        takt::read_file(path.c_str(), takt::Span<std::uint8_t>{buffer.data(), buffer.size()})};
    return count.has_value() ? std::string{reinterpret_cast<const char*>(buffer.data()), count.value()} : std::string{};
}

std::size_t line_count(const std::string& text) {
    std::size_t count{0U};
    for (const char character : text) {
        count += (character == '\n') ? 1U : 0U;
    }
    return count;
}

/// Pushes @p count lines "line <i>" into @p inbox, one second apart.
void push_lines(logw::LineInbox& inbox, const std::size_t count) {
    for (std::size_t i{0U}; i < count; ++i) {
        REQUIRE(inbox.push(logw::Level::kInfo, static_cast<std::int64_t>(i + 1U) * 1000, "line " + std::to_string(i)));
    }
}

}  // namespace

TEST_CASE(view_drain_and_save_keeps_every_line_with_a_small_history) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    const std::string path{directory.entry("app.txt")};
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(64U, 256U) == takt::Status::kOk);
    push_lines(inbox, 10U);
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{3U, 1024U}) == takt::Status::kOk);
    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = path;
    config.every = 100U;
    REQUIRE(save.start(config) == takt::Status::kOk);
    const std::array<logw::ViewSource, 1U> sources{{logw::view_source(inbox)}};
    const logw::WallClock clock{logw::WallClock::now()};

    takt::Status saved{takt::Status::kInvalidArgument};
    // Ten lines into a history of three: drained in rounds of three, each saved before the next.
    CHECK(logw::drain_and_save(takt::Span<const logw::ViewSource>{sources.data(), sources.size()}, store, clock, 100U,
                               save, 0, saved) == 10U);
    CHECK(saved == takt::Status::kOk);
    CHECK(store.size() == 3U);
    CHECK(save.stop() == takt::Status::kOk);
    const std::string text{file_text(path)};
    CHECK(line_count(text) == 10U);
    CHECK(text.find("line 0\n") != std::string::npos);
    CHECK(text.find("line 9\n") != std::string::npos);
}

TEST_CASE(view_drain_and_save_asks_at_most_max_per_source) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::LineInbox inbox{};
    REQUIRE(inbox.init(64U, 256U) == takt::Status::kOk);
    push_lines(inbox, 10U);
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{3U, 1024U}) == takt::Status::kOk);
    const std::array<logw::ViewSource, 1U> sources{{logw::view_source(inbox)}};
    const takt::Span<const logw::ViewSource> span{sources.data(), sources.size()};
    const logw::WallClock clock{logw::WallClock::now()};

    logw::AutoSave save{};
    logw::AutoSaveConfig config{};
    config.path = directory.entry("app.txt");
    REQUIRE(save.start(config) == takt::Status::kOk);
    takt::Status saved{takt::Status::kInvalidArgument};
    CHECK(logw::drain_and_save(span, store, clock, 5U, save, 0, saved) == 5U);  // Rounds of 3, then 2.
    CHECK(store.total() == 5U);
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(save.saved_lines() == 5U);

    // Stopped: drain_sources() with the same limit.
    CHECK(logw::drain_and_save(span, store, clock, 2U, save, 0, saved) == 2U);
    CHECK(saved == takt::Status::kOk);
    CHECK(store.total() == 7U);
    CHECK(save.saved_lines() == 5U);
}

TEST_CASE(view_autosave_note) {
    const test::TempDirectory directory{};
    REQUIRE(directory.valid());
    logw::AutoSave save{};
    std::string note{"old"};
    CHECK(!logw::autosave_note(save, note));
    CHECK(note.empty());

    // Before the first write; the path is sanitised (a tab becomes a space).
    logw::AutoSaveConfig config{};
    config.path = "a\tb.txt";
    config.every = 2U;
    REQUIRE(save.start(config) == takt::Status::kOk);
    CHECK(!logw::autosave_note(save, note));
    CHECK(note == "autosave: every 2 lines to a b.txt");

    // After a write.
    const std::string path{directory.entry("app.txt")};
    config.path = path;
    REQUIRE(save.start(config) == takt::Status::kOk);
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{10U, 1024U}) == takt::Status::kOk);
    store.add(logw::Level::kInfo, 1000, "a");
    store.add(logw::Level::kInfo, 2000, "b");
    REQUIRE(save.add_new_lines(store, 0U, store.generation(), 0) == takt::Status::kOk);
    CHECK(!logw::autosave_note(save, note));
    CHECK(note == "autosave: 2 lines saved, last file " + path);

    // Stopped by a file error.
    const std::string missing{directory.entry("missing") + "/app.txt"};
    config.path = missing;
    config.every = 1U;
    REQUIRE(save.start(config) == takt::Status::kOk);
    CHECK(save.add_new_lines(store, 1U, store.generation(), 0) != takt::Status::kOk);
    REQUIRE(save.error() != takt::Status::kOk);
    CHECK(logw::autosave_note(save, note));
    CHECK(note == "autosave stopped (" + std::string{takt::to_string(save.error())} + "): " + missing);

    // Stopped by the user: nothing.
    REQUIRE(save.start(config) == takt::Status::kOk);
    CHECK(save.stop() == takt::Status::kOk);
    CHECK(!logw::autosave_note(save, note));
    CHECK(note.empty());
}
