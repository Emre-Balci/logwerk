/// @file test_custom_levels.cpp
/// @brief The core with a LevelSet of the user's (V03): the producer's mask, the store's routing, format files
///        and the guess, export, the layout's level count and the frame's names.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/level/level.hpp"
#include "logw/level/level_set.hpp"
#include "logw/log/export.hpp"
#include "logw/log/line_format.hpp"
#include "logw/log/logger.hpp"
#include "logw/log/store.hpp"
#include "logw/view/banner.hpp"
#include "logw/view/frame.hpp"
#include "logw/view/layout.hpp"
#include "takt/core/status.hpp"
#include "takt/time/clock.hpp"
#include "test_framework.hpp"

namespace {

using logw::Level;

const Level kNotice{logw::custom_level(0U)};
const Level kAudit{logw::custom_level(1U)};

/// DEBUG, INFO, NOTICE (word "note"), WARN, ERROR, SECURITY (custom 1, emphasised, bright magenta); TRACE and FATAL
/// removed; default INFO.
logw::LevelSet custom_set(const logw::RemovedLevels removed) noexcept {
    std::array<logw::LevelInfo, logw::kMaxLevels> infos{};
    for (std::size_t i{0U}; i < logw::kLevelCount; ++i) {
        infos[i] = logw::builtin_level_info(logw::level_from_index(i));
    }
    logw::LevelInfo& notice{infos[logw::level_index(kNotice)]};
    static_cast<void>(notice.name.assign("NOTICE"));
    static_cast<void>(notice.words[0].assign("note"));
    notice.word_count = 1U;
    notice.style.foreground = logw::Color::kBrightCyan;
    logw::LevelInfo& audit{infos[logw::level_index(kAudit)]};
    static_cast<void>(audit.name.assign("SECURITY"));
    audit.style.foreground = logw::Color::kBrightMagenta;
    audit.emphasis = true;
    const std::array<Level, logw::kMaxLevels> order{
        {Level::kDebug, Level::kInfo, kNotice, Level::kWarn, Level::kError, kAudit}};
    logw::LevelSet set{};
    static_cast<void>(set.assign(infos, order, 6U, Level::kInfo, removed));
    return set;
}

struct Drained final {
    std::array<Level, 8U> levels{};
    std::size_t count{0U};
};

void collect(const logw::Entry& entry, void* const context) noexcept {
    Drained& drained{*static_cast<Drained*>(context)};
    if (drained.count < drained.levels.size()) {
        drained.levels[drained.count] = entry.level;
        ++drained.count;
    }
}

logw::Logger<16U> g_log{};

}  // namespace

TEST_CASE(custom_levels_logger_mask) {
    const logw::LevelSet set{custom_set(logw::RemovedLevels::kHide)};
    g_log.set_min_level(Level::kTrace);
    CHECK(g_log.enabled(kNotice));  // ids above FATAL pass any built-in minimum…
    g_log.set_min_level(Level::kFatal);
    CHECK(g_log.enabled(kNotice));
    CHECK(!g_log.enabled(Level::kError));
    CHECK(g_log.min_level() == Level::kFatal);
    // …and the set's order through set_enabled_levels().
    g_log.set_enabled_levels(set.mask_from(kNotice));
    CHECK(g_log.min_level() == Level::kFatal);
    CHECK(!g_log.enabled(Level::kInfo));
    CHECK(g_log.enabled(kNotice));
    CHECK(g_log.enabled(Level::kWarn));
    CHECK(g_log.enabled(kAudit));
    CHECK(!g_log.enabled(Level::kFatal));  // not in use
    CHECK(!g_log.enabled(logw::custom_level(5U)));
    g_log.info("skipped");
    g_log.log(kNotice, "kept");
    g_log.log(kAudit, "kept {}", 2);
    Drained drained{};
    CHECK(g_log.drain(&collect, &drained, 8U) == 2U);
    CHECK(drained.levels[0] == kNotice);
    CHECK(drained.levels[1] == kAudit);
    g_log.set_min_level(Level::kTrace);
}

TEST_CASE(custom_levels_store_routes) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{100U, 64U}) == takt::Status::kOk);
    CHECK(store.levels().size() == logw::kLevelCount);
    store.set_levels(custom_set(logw::RemovedLevels::kHide));
    store.add(Level::kTrace, 1, "hidden");
    store.add(kNotice, 2, "notice");
    store.add(Level::kFatal, 3, "hidden too");
    store.add(logw::custom_level(7U), 4, "undefined: hidden");
    store.add(kAudit, 5, "audit");
    CHECK(store.size() == 2U);
    CHECK(store.total() == 2U);
    CHECK(store.summary(Level::kTrace).count == 0U);
    CHECK(store.summary(kNotice).count == 1U);
    CHECK(store.summary(kAudit).latest_text == std::string{"audit"});

    store.set_levels(custom_set(logw::RemovedLevels::kDefault));
    store.add(Level::kFatal, 6, "now INFO");
    CHECK(store.size() == 3U);
    CHECK(store.line(2U).level == Level::kInfo);
    CHECK(store.summary(Level::kInfo).count == 1U);
    CHECK(store.summary(Level::kFatal).count == 0U);
}

TEST_CASE(custom_levels_set_levels_reroutes_held_lines) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{100U, 64U}) == takt::Status::kOk);
    store.add(Level::kTrace, 1, "t");
    store.add(Level::kInfo, 2, "i");
    store.add(Level::kFatal, 3, "f");
    store.add(Level::kWarn, 4, "w");
    const std::uint64_t generation{store.generation()};
    const std::uint64_t version{store.version()};
    store.set_levels(custom_set(logw::RemovedLevels::kHide));
    CHECK(store.generation() == (generation + 1U));
    CHECK(store.version() > version);
    REQUIRE(store.size() == 2U);
    CHECK(store.total() == 2U);
    CHECK(store.line(0U).text == std::string{"i"});
    CHECK(store.line(1U).text == std::string{"w"});
    CHECK(store.summary(Level::kTrace).count == 0U);  // no longer in use: emptied
    CHECK(store.summary(Level::kInfo).count == 1U);   // kept

    logw::LogStore other{};
    REQUIRE(other.init(logw::StoreConfig{100U, 64U}) == takt::Status::kOk);
    other.add(Level::kTrace, 1, "t");
    other.add(Level::kInfo, 2, "i");
    other.set_levels(custom_set(logw::RemovedLevels::kDefault));
    REQUIRE(other.size() == 2U);
    CHECK(other.line(0U).level == Level::kInfo);
    CHECK(other.line(0U).text == std::string{"t"});

    // Back to the built-in levels: every line held stays.
    other.set_levels(logw::builtin_levels());
    CHECK(other.size() == 2U);
}

TEST_CASE(custom_levels_set_levels_on_a_wrapped_ring) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{3U, 64U}) == takt::Status::kOk);
    store.add(Level::kInfo, 1, "a");
    store.add(Level::kWarn, 2, "b");
    store.add(Level::kFatal, 3, "c");
    store.add(Level::kInfo, 4, "d");
    store.add(Level::kWarn, 5, "e");  // The ring has wrapped: it holds c, d, e, the oldest not first in memory.
    REQUIRE(store.size() == 3U);
    CHECK(store.line(0U).text == std::string{"c"});

    store.set_levels(custom_set(logw::RemovedLevels::kHide));  // FATAL is no longer in use.
    REQUIRE(store.size() == 2U);
    CHECK(store.line(0U).text == std::string{"d"});
    CHECK(store.line(1U).text == std::string{"e"});
    CHECK(store.total() == 2U);

    // Adding goes on in order, and the ring wraps again at its capacity.
    store.add(Level::kInfo, 6, "f");
    store.add(Level::kError, 7, "g");
    REQUIRE(store.size() == 3U);
    CHECK(store.line(0U).text == std::string{"e"});
    CHECK(store.line(1U).text == std::string{"f"});
    CHECK(store.line(2U).text == std::string{"g"});

    // Every line kept (FATAL given the default level): the order is still oldest first.
    logw::LogStore other{};
    REQUIRE(other.init(logw::StoreConfig{3U, 64U}) == takt::Status::kOk);
    other.add(Level::kInfo, 1, "a");
    other.add(Level::kInfo, 2, "b");
    other.add(Level::kFatal, 3, "c");
    other.add(Level::kInfo, 4, "d");
    other.set_levels(custom_set(logw::RemovedLevels::kDefault));
    REQUIRE(other.size() == 3U);
    CHECK(other.line(0U).text == std::string{"b"});
    CHECK(other.line(1U).text == std::string{"c"});
    CHECK(other.line(1U).level == Level::kInfo);
    CHECK(other.line(2U).text == std::string{"d"});
    other.add(Level::kWarn, 5, "e");
    CHECK(other.line(0U).text == std::string{"c"});
    CHECK(other.line(2U).text == std::string{"e"});
}

TEST_CASE(custom_levels_line_format_and_guess) {
    const logw::LevelSet set{custom_set(logw::RemovedLevels::kHide)};
    logw::LineFormat format{};
    std::size_t line{0U};
    REQUIRE(logw::parse_line_format("format = [{level}] {message}\nlevel.notice = N, NTC\n", format, line, set) ==
            takt::Status::kOk);
    CHECK(format.level_words[logw::level_index(kNotice)].size() == 2U);
    logw::ReadLine read{logw::read_line(format, "[NTC] hello")};
    CHECK(read.matched);
    CHECK(read.level == kNotice);
    CHECK(read.message == std::string_view{"hello"});
    read = logw::read_line(format, "[security] x");
    CHECK(read.matched);
    CHECK(read.level == kAudit);
    read = logw::read_line(format, "[note] x");
    CHECK(read.level == kNotice);
    // A level the built-in set does not know does not match there.
    CHECK(logw::parse_line_format("format = {level} {message}\nlevel.notice = N\n", format, line) ==
          takt::Status::kInvalidArgument);
    CHECK(line == 2U);

    logw::LineFormat none{};
    read = logw::read_line(none, "12:00 SECURITY login as root");
    CHECK(read.level == Level::kInfo);  // the built-in levels do not know SECURITY
    none.levels = set;
    read = logw::read_line(none, "12:00 SECURITY login as root");
    CHECK(!read.matched);
    CHECK(read.level == kAudit);
    read = logw::read_line(none, "nothing to find");
    CHECK(read.level == Level::kInfo);  // the default
    read = logw::read_line(none, "[T] tick");
    CHECK(read.level == Level::kTrace);  // removed: the store hides it
}

TEST_CASE(custom_levels_export) {
    const logw::LevelSet set{custom_set(logw::RemovedLevels::kHide)};
    std::string out{};
    logw::append_export_line(logw::ExportFormat::kText, logw::StoredLine{kAudit, 0, "x"}, 0, out, set);
    logw::append_export_line(logw::ExportFormat::kText, logw::StoredLine{Level::kInfo, 0, "y"}, 0, out, set);
    logw::append_export_line(logw::ExportFormat::kCsv, logw::StoredLine{kNotice, 0, "z"}, 0, out, set);
    CHECK(out == std::string{"1970-01-01 00:00:00.000 SECURITY x\n"
                             "1970-01-01 00:00:00.000 INFO     y\n"
                             "1970-01-01 00:00:00.000,NOTICE,\"z\"\r\n"});
}

TEST_CASE(custom_levels_layout_count) {
    logw::LayoutInput input{logw::Size{80U, 24U}, logw::Size{}, 3U};
    input.level_count = 9U;
    logw::Layout result{logw::layout(input)};
    CHECK(result.levels.rows == 9U);
    CHECK(result.first_level == 0U);
    CHECK(result.logs.rows == 14U);
    input.screen = logw::Size{80U, 8U};  // A = 4: the 4 most severe of 9
    result = logw::layout(input);
    CHECK(result.levels.rows == 4U);
    CHECK(result.first_level == 5U);
    input.level_count = 0U;  // clamped to 1
    result = logw::layout(input);
    CHECK(result.levels.rows == 1U);
    CHECK(result.first_level == 0U);
    input.level_count = 40U;  // clamped to kMaxLevels
    input.screen = logw::Size{80U, 40U};
    result = logw::layout(input);
    CHECK(result.levels.rows == 16U);
    input.screen = logw::Size{80U, 4U};  // no header
    result = logw::layout(input);
    CHECK(result.first_level == 16U);
}

TEST_CASE(custom_levels_frame) {
    logw::LogStore store{};
    REQUIRE(store.init(logw::StoreConfig{10U, 1024U}) == takt::Status::kOk);
    store.set_levels(custom_set(logw::RemovedLevels::kHide));
    store.add(kAudit, 0, "root login");
    store.add(Level::kInfo, 0, "ready");
    logw::LayoutInput input{logw::Size{60U, 12U}, logw::Size{}, 3U};
    input.level_count = store.levels().size();
    const logw::Layout screen{logw::layout(input)};
    REQUIRE(screen.levels.rows == 6U);
    logw::Frame frame{};
    REQUIRE(frame.resize(logw::Size{60U, 12U}) == takt::Status::kOk);
    logw::ComposeOptions options{};
    options.show_time = false;
    REQUIRE(logw::compose_frame(store, logw::Banner{}, screen, options, frame) == takt::Status::kOk);
    // Names padded to 8 ("SECURITY"): the count from column 9, the time from 17, the latest text from 30.
    CHECK(frame.row_text(0U).substr(0U, 9U) == std::string{"DEBUG    "});
    CHECK(frame.row_text(2U).substr(0U, 6U) == std::string{"NOTICE"});
    const std::string security{frame.row_text(5U)};
    CHECK(security.substr(0U, 8U) == std::string{"SECURITY"});
    CHECK(security.substr(30U, 10U) == std::string{"root login"});
    CHECK(frame.at(0U, 5U).style.foreground == logw::Color::kBrightMagenta);
    CHECK(frame.at(30U, 5U).style.foreground == logw::Color::kBrightMagenta);  // emphasised message
    // Logs: the name padded to 8 and a space.
    CHECK(frame.row_text(10U).substr(0U, 19U) == std::string{"SECURITY root login"});
    CHECK(frame.row_text(11U).substr(0U, 14U) == std::string{"INFO     ready"});
    CHECK(logw::level_row_full_columns(8U) == 38U);
    CHECK(logw::level_row_short_columns(8U) == 17U);
}
