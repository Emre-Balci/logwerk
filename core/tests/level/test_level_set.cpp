/// @file test_level_set.cpp
/// @brief Tests of LevelSet (level_set.hpp): the built-in set, assign(), routing, finding and detecting levels.

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/level/level.hpp"
#include "logw/level/level_set.hpp"
#include "logw/view/style.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

using logw::Level;

/// A set of DEBUG, INFO, NOTICE (custom 0, words "note"), WARN, ERROR, AUDIT (custom 1, emphasised, black on
/// yellow); TRACE and FATAL removed.
struct Custom final {
    std::array<logw::LevelInfo, logw::kMaxLevels> infos{};
    std::array<Level, logw::kMaxLevels> order{};
    std::size_t count{0U};
};

Custom custom_levels() noexcept {
    Custom made{};
    for (std::size_t i{0U}; i < logw::kLevelCount; ++i) {
        made.infos[i] = logw::builtin_level_info(logw::level_from_index(i));
    }
    logw::LevelInfo& notice{made.infos[logw::level_index(logw::custom_level(0U))]};
    static_cast<void>(notice.name.assign("Notice"));
    static_cast<void>(notice.words[0].assign("NOTE"));
    notice.word_count = 1U;
    notice.style.foreground = logw::Color::kBrightCyan;
    logw::LevelInfo& audit{made.infos[logw::level_index(logw::custom_level(1U))]};
    static_cast<void>(audit.name.assign("AUDIT"));
    audit.style = logw::Style{logw::Color::kBlack, logw::Color::kYellow, true, false};
    audit.emphasis = true;
    made.order = {
        {Level::kDebug, Level::kInfo, logw::custom_level(0U), Level::kWarn, Level::kError, logw::custom_level(1U)}};
    made.count = 6U;
    return made;
}

}  // namespace

TEST_CASE(level_ids) {
    CHECK(logw::level_index(logw::custom_level(0U)) == 6U);
    CHECK(logw::level_index(logw::custom_level(9U)) == 15U);
    CHECK(logw::custom_level(10U) == Level::kFatal);
    CHECK(logw::is_builtin(Level::kFatal));
    CHECK(!logw::is_builtin(logw::custom_level(0U)));
    CHECK(logw::level_index(logw::level_from_index(15U)) == 15U);
    CHECK(logw::level_from_index(16U) == Level::kFatal);
    CHECK(logw::to_string(logw::custom_level(0U)) == std::string_view{"?"});
}

TEST_CASE(level_set_builtin) {
    const logw::LevelSet& set{logw::builtin_levels()};
    REQUIRE(set.size() == logw::kLevelCount);
    for (std::size_t i{0U}; i < logw::kLevelCount; ++i) {
        CHECK(set.at(i) == logw::level_from_index(i));
        CHECK(set.order_of(logw::level_from_index(i)) == i);
        CHECK(set.name(logw::level_from_index(i)) == logw::to_string(logw::level_from_index(i)));
        CHECK(set.info(logw::level_from_index(i)).style == logw::level_style(logw::level_from_index(i)));
        CHECK(set.message_style(logw::level_from_index(i)) == logw::message_style(logw::level_from_index(i)));
    }
    CHECK(set.name_width() == 5U);
    CHECK(set.default_level() == Level::kInfo);
    CHECK(set.removed() == logw::RemovedLevels::kHide);
    CHECK(set.mask() == 0x3FU);
    CHECK(set.mask_from(Level::kWarn) == 0x38U);
    CHECK(!set.contains(logw::custom_level(0U)));
    CHECK(set.name(logw::custom_level(0U)) == std::string_view{"?"});
    CHECK(set.at(99U) == Level::kInfo);
    CHECK(logw::LevelSet{}.size() == 0U);
}

TEST_CASE(level_set_assign) {
    const Custom made{custom_levels()};
    logw::LevelSet set{};
    REQUIRE(set.assign(made.infos, made.order, made.count, logw::custom_level(0U), logw::RemovedLevels::kHide) ==
            takt::Status::kOk);
    CHECK(set.size() == 6U);
    CHECK(set.at(2U) == logw::custom_level(0U));
    CHECK(set.name(logw::custom_level(0U)) == std::string_view{"NOTICE"});                // upper case
    CHECK(set.info(logw::custom_level(0U)).words[0].view() == std::string_view{"note"});  // lower case
    CHECK(set.name_width() == 6U);
    CHECK(!set.contains(Level::kTrace));
    CHECK(set.name(Level::kTrace) == std::string_view{"TRACE"});  // a removed built-in keeps its description
    CHECK(set.mask() == (0x1EU | 0x40U | 0x80U));
    CHECK(set.mask_from(logw::custom_level(0U)) == (0x18U | 0x40U | 0x80U));
    CHECK(set.mask_from(Level::kTrace) == set.mask());
    // Message styles: AUDIT has a background: its messages take it as their colour.
    const logw::Style audit{set.message_style(logw::custom_level(1U))};
    CHECK(audit.foreground == logw::Color::kYellow);
    CHECK(audit.background == logw::Color::kDefault);
    CHECK(audit.bold);
    CHECK(set.message_style(logw::custom_level(0U)) == logw::kPlainStyle);

    // Errors leave the set as it was.
    Custom bad{custom_levels()};
    CHECK(set.assign(bad.infos, bad.order, 0U, Level::kInfo, logw::RemovedLevels::kHide) ==
          takt::Status::kInvalidArgument);
    CHECK(set.assign(bad.infos, bad.order, 17U, Level::kInfo, logw::RemovedLevels::kHide) ==
          takt::Status::kInvalidArgument);
    CHECK(set.assign(bad.infos, bad.order, bad.count, Level::kTrace, logw::RemovedLevels::kHide) ==
          takt::Status::kInvalidArgument);  // the default is not listed
    bad.order[1] = Level::kDebug;
    CHECK(set.assign(bad.infos, bad.order, bad.count, Level::kDebug, logw::RemovedLevels::kHide) ==
          takt::Status::kInvalidArgument);  // listed twice
    bad = custom_levels();
    static_cast<void>(bad.infos[logw::level_index(logw::custom_level(1U))].name.assign("ERR"));
    CHECK(set.assign(bad.infos, bad.order, bad.count, Level::kInfo, logw::RemovedLevels::kHide) ==
          takt::Status::kInvalidArgument);  // ERROR's built-in word
    bad = custom_levels();
    static_cast<void>(bad.infos[logw::level_index(logw::custom_level(1U))].name.assign("note"));
    CHECK(set.assign(bad.infos, bad.order, bad.count, Level::kInfo, logw::RemovedLevels::kHide) ==
          takt::Status::kInvalidArgument);  // NOTICE's word
    bad = custom_levels();
    static_cast<void>(bad.infos[logw::level_index(logw::custom_level(1U))].name.assign("AU DIT"));
    CHECK(set.assign(bad.infos, bad.order, bad.count, Level::kInfo, logw::RemovedLevels::kHide) ==
          takt::Status::kInvalidArgument);
    bad = custom_levels();
    bad.order[5] = logw::custom_level(2U);  // no name
    CHECK(set.assign(bad.infos, bad.order, bad.count, Level::kInfo, logw::RemovedLevels::kHide) ==
          takt::Status::kInvalidArgument);
    CHECK(set.size() == 6U);
    CHECK(set.default_level() == logw::custom_level(0U));

    // A removed built-in level's words are free: "crit" (FATAL's) may name a new level.
    Custom free{custom_levels()};
    static_cast<void>(free.infos[logw::level_index(logw::custom_level(1U))].name.assign("CRIT"));
    REQUIRE(set.assign(free.infos, free.order, free.count, Level::kInfo, logw::RemovedLevels::kDefault) ==
            takt::Status::kOk);
    Level found{Level::kInfo};
    CHECK(set.find("crit", found));
    CHECK(found == logw::custom_level(1U));
    CHECK(set.find("fatal", found));  // still FATAL's, so that its lines can be hidden
    CHECK(found == Level::kFatal);
}

TEST_CASE(level_set_route) {
    const Custom made{custom_levels()};
    logw::LevelSet set{};
    REQUIRE(set.assign(made.infos, made.order, made.count, Level::kInfo, logw::RemovedLevels::kHide) ==
            takt::Status::kOk);
    Level out{Level::kDebug};
    CHECK(set.route(Level::kWarn, out));
    CHECK(out == Level::kWarn);
    CHECK(set.route(logw::custom_level(1U), out));
    CHECK(out == logw::custom_level(1U));
    out = Level::kDebug;
    CHECK(!set.route(Level::kTrace, out));
    CHECK(!set.route(logw::custom_level(5U), out));
    CHECK(out == Level::kDebug);
    REQUIRE(set.assign(made.infos, made.order, made.count, Level::kWarn, logw::RemovedLevels::kDefault) ==
            takt::Status::kOk);
    CHECK(set.route(Level::kFatal, out));
    CHECK(out == Level::kWarn);
}

TEST_CASE(level_set_find_and_detect) {
    const Custom made{custom_levels()};
    logw::LevelSet set{};
    REQUIRE(set.assign(made.infos, made.order, made.count, Level::kInfo, logw::RemovedLevels::kHide) ==
            takt::Status::kOk);
    Level level{Level::kDebug};
    CHECK(set.find("Notice", level));
    CHECK(level == logw::custom_level(0U));
    CHECK(set.find("NOTE", level));
    CHECK(level == logw::custom_level(0U));
    CHECK(set.find("warning", level));
    CHECK(level == Level::kWarn);
    CHECK(set.find("trace", level));  // removed, still found
    CHECK(level == Level::kTrace);
    level = Level::kDebug;
    CHECK(!set.find("", level));
    CHECK(!set.find("notices", level));
    CHECK(level == Level::kDebug);

    struct Case final {
        std::string_view line;
        bool found;
        Level level;
    };
    const std::array<Case, 11U> cases{{
        {"12:00:01 NOTICE disk 91%", true, logw::custom_level(0U)},
        {"[note] x", true, logw::custom_level(0U)},
        {"audit: user root", true, logw::custom_level(1U)},
        {"[W] disk", true, Level::kWarn},
        {"[T] tick", true, Level::kTrace},
        {"W disk", false, Level::kDebug},
        {"errors: 0", false, Level::kDebug},
        {"", false, Level::kDebug},
        {"2026-11-24T10:00:00Z E [F] boom", true, Level::kFatal},
        {"Information: ready", true, Level::kInfo},
        {"[ab] [no] x", false, Level::kDebug},
    }};
    for (const Case& item : cases) {
        Level detected{Level::kDebug};
        CHECK(set.detect(item.line, detected) == item.found);
        CHECK(detected == item.level);
    }
    // Two-letter words of a level count in brackets only.
    Custom two{custom_levels()};
    static_cast<void>(two.infos[logw::level_index(logw::custom_level(1U))].name.assign("OK"));
    REQUIRE(set.assign(two.infos, two.order, two.count, Level::kInfo, logw::RemovedLevels::kHide) == takt::Status::kOk);
    Level detected{Level::kDebug};
    CHECK(set.detect("[OK] done", detected));
    CHECK(detected == logw::custom_level(1U));
    detected = Level::kDebug;
    CHECK(!set.detect("OK done", detected));
}

TEST_CASE(level_set_detect_ignores_a_word_cut_by_the_window) {
    const Custom made{custom_levels()};
    logw::LevelSet set{};
    REQUIRE(set.assign(made.infos, made.order, made.count, Level::kInfo, logw::RemovedLevels::kHide) ==
            takt::Status::kOk);
    Level detected{Level::kDebug};
    // "errata" cut to "err" by the window's end, and "NOTICES" to "NOTICE": neither decides.
    CHECK(!set.detect(std::string(93U, ' ') + "errata", detected));
    CHECK(!set.detect(std::string(90U, ' ') + "NOTICES", detected));
    CHECK(detected == Level::kDebug);
    // Ending exactly at the window's end: at the line's end, or before a non-letter.
    CHECK(set.detect(std::string(93U, ' ') + "err", detected));
    CHECK(detected == Level::kError);
    detected = Level::kDebug;
    CHECK(set.detect(std::string(90U, ' ') + "NOTICE 1", detected));
    CHECK(detected == logw::custom_level(0U));
    detected = Level::kDebug;
    CHECK(set.detect("[W]" + std::string(87U, ' ') + "errata", detected));
    CHECK(detected == Level::kWarn);
}

TEST_CASE(level_set_palette) {
    CHECK(logw::palette_color(0U) == logw::palette_color(10U));
    CHECK(logw::palette_color(0U) != logw::palette_color(1U));
    const logw::LevelInfo info{logw::builtin_level_info(Level::kError)};
    CHECK(info.name.view() == std::string_view{"ERROR"});
    CHECK(info.emphasis);
    CHECK(!info.color.set);
    CHECK(logw::builtin_level_info(logw::custom_level(0U)).name.empty());
}
