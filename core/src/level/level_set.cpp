/// @file level_set.cpp
/// @brief LevelSet: the levels in use, their order, words and looks (level_set.hpp). The levels file's parser and
///        writer are in level_file.cpp.

#include "logw/level/level_set.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace logw {
namespace {

[[nodiscard]] constexpr char ascii_lower(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
}

[[nodiscard]] constexpr char ascii_upper(const char character) noexcept {
    return ((character >= 'a') && (character <= 'z')) ? static_cast<char>(character - 'a' + 'A') : character;
}

[[nodiscard]] constexpr bool is_ascii_letter(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) || ((character >= 'a') && (character <= 'z'));
}

[[nodiscard]] bool same_ignoring_case(const std::string_view left, const std::string_view right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t i{0U}; i < left.size(); ++i) {
        if (ascii_lower(left[i]) != ascii_lower(right[i])) {
            return false;
        }
    }
    return true;
}

/// Whether @p text is 1 … @p max ASCII letters.
[[nodiscard]] bool letters_only(const std::string_view text, const std::size_t max) noexcept {
    if (text.empty() || (text.size() > max)) {
        return false;
    }
    return std::all_of(text.begin(), text.end(),
                       [](const char character) noexcept { return is_ascii_letter(character); });
}

/// The built-in level a lone letter stands for in "[X]".
[[nodiscard]] bool level_of_letter(const char letter, Level& level) noexcept {
    constexpr std::array<char, kLevelCount> kLetters{{'t', 'd', 'i', 'w', 'e', 'f'}};
    const char lower{ascii_lower(letter)};
    for (std::size_t i{0U}; i < kLetters.size(); ++i) {
        if (kLetters[i] == lower) {
            level = level_from_index(i);
            return true;
        }
    }
    return false;
}

/// The palette of new levels: drawn for logwerk, readable on dark and light backgrounds.
constexpr std::array<std::uint32_t, 10U> kPalette{{
    0x4FC1E9U,  // sky
    0xC678DDU,  // violet
    0xE5945BU,  // amber
    0x56B6A2U,  // teal
    0xE06C9FU,  // pink
    0x8FA8FFU,  // periwinkle
    0xB5C252U,  // olive
    0xD9A55BU,  // sand
    0x7FC97FU,  // leaf
    0xF07178U,  // coral
}};

LevelSet make_builtin_levels() noexcept {
    const auto described_levels{std::make_unique<std::array<LevelInfo, kMaxLevels>>()};  // too large for the stack
    std::array<LevelInfo, kMaxLevels>& infos{*described_levels};
    std::array<Level, kMaxLevels> order{};
    for (std::size_t i{0U}; i < kLevelCount; ++i) {
        infos[i] = builtin_level_info(level_from_index(i));
        order[i] = level_from_index(i);
    }
    LevelSet set{};
    // Cannot fail: the built-in levels keep every rule of assign() (tested).
    static_cast<void>(set.assign(infos, order, kLevelCount, Level::kInfo, RemovedLevels::kHide));
    return set;
}

}  // namespace

LevelInfo builtin_level_info(const Level level) noexcept {
    LevelInfo info{};
    if (is_builtin(level)) {
        // Cannot fail: the built-in names are shorter than kMaxLevelNameBytes.
        static_cast<void>(info.name.assign(to_string(level)));
        info.style = level_style(level);
        info.emphasis = (level == Level::kError) || (level == Level::kFatal);
    }
    return info;
}

std::uint32_t palette_color(const std::size_t n) noexcept {
    return kPalette[n % kPalette.size()];
}

const LevelSet& builtin_levels() noexcept {
    static const LevelSet builtin{make_builtin_levels()};
    return builtin;
}

std::size_t LevelSet::size() const noexcept {
    return size_;
}

Level LevelSet::at(const std::size_t order) const noexcept {
    return (order < size_) ? order_[order] : default_;
}

bool LevelSet::contains(const Level level) const noexcept {
    return order_of(level) < size_;
}

std::size_t LevelSet::order_of(const Level level) const noexcept {
    for (std::size_t i{0U}; i < size_; ++i) {
        if (order_[i] == level) {
            return i;
        }
    }
    return size_;
}

const LevelInfo& LevelSet::info(const Level level) const noexcept {
    static const LevelInfo none{};
    const std::size_t index{level_index(level)};
    return (index < kMaxLevels) ? infos_[index] : none;
}

std::string_view LevelSet::name(const Level level) const noexcept {
    const LevelInfo& described{info(level)};
    return described.name.empty() ? std::string_view{"?"} : described.name.view();
}

std::size_t LevelSet::name_width() const noexcept {
    std::size_t width{0U};
    for (std::size_t i{0U}; i < size_; ++i) {
        const std::size_t length{infos_[level_index(order_[i])].name.size()};
        width = (length > width) ? length : width;
    }
    return width;
}

Style LevelSet::message_style(const Level level) const noexcept {
    const LevelInfo& described{info(level)};
    Style style{};
    if (!described.emphasis) {
        return style;
    }
    if ((level == Level::kError) || (level == Level::kFatal)) {
        return ::logw::message_style(level);
    }
    style.foreground =
        (described.style.background != Color::kDefault) ? described.style.background : described.style.foreground;
    style.bold = described.style.bold;
    return style;
}

Level LevelSet::default_level() const noexcept {
    return default_;
}

RemovedLevels LevelSet::removed() const noexcept {
    return removed_;
}

bool LevelSet::route(const Level level, Level& out) const noexcept {
    if (contains(level)) {
        out = level;
        return true;
    }
    if (removed_ == RemovedLevels::kDefault) {
        out = default_;
        return true;
    }
    return false;
}

std::uint32_t LevelSet::mask() const noexcept {
    std::uint32_t bits{0U};
    for (std::size_t i{0U}; i < size_; ++i) {
        bits |= (1U << level_index(order_[i]));
    }
    return bits;
}

std::uint32_t LevelSet::mask_from(const Level level) const noexcept {
    const std::size_t first{order_of(level)};
    if (first >= size_) {
        return mask();
    }
    std::uint32_t bits{0U};
    for (std::size_t i{first}; i < size_; ++i) {
        bits |= (1U << level_index(order_[i]));
    }
    return bits;
}

bool LevelSet::find(const std::string_view word, Level& level) const noexcept {
    if (word.empty()) {
        return false;
    }
    // The names and extra words of the levels in use.
    for (std::size_t i{0U}; i < size_; ++i) {
        const LevelInfo& described{infos_[level_index(order_[i])]};
        bool found{same_ignoring_case(word, described.name.view())};
        for (std::size_t w{0U}; (w < described.word_count) && (w < kMaxExtraLevelWords) && !found; ++w) {
            found = same_ignoring_case(word, described.words[w].view());
        }
        if (found) {
            level = order_[i];
            return true;
        }
    }
    // The built-in words: of a level in use, or else of a removed one (its lines can then be hidden).
    Level builtin{Level::kInfo};
    if (takt::is_ok(parse_level(word, builtin))) {
        level = builtin;
        return true;
    }
    return false;
}

bool LevelSet::detect(const std::string_view line, Level& level) const noexcept {
    const std::size_t size{(line.size() < kDetectWindow) ? line.size() : kDetectWindow};
    std::size_t position{0U};
    while (position < size) {
        while ((position < size) && !is_ascii_letter(line[position])) {
            ++position;
        }
        const std::size_t start{position};
        while ((position < size) && is_ascii_letter(line[position])) {
            ++position;
        }
        const std::size_t length{position - start};
        // A word the window cuts (a letter follows it in the line) is not the word the line holds: "errata" cut
        // to "err" decides nothing. It is the window's last word, so nothing else can decide.
        const bool cut{(position == size) && (size < line.size()) && is_ascii_letter(line[size])};
        if ((length == 0U) || cut) {
            break;
        }
        const std::string_view word{line.substr(start, length)};
        if (length >= 3U) {
            if (find(word, level)) {
                return true;
            }
        } else if ((start > 0U) && (position < size) && (line[start - 1U] == '[') && (line[position] == ']')) {
            Level found{Level::kInfo};
            if (find(word, found) || ((length == 1U) && level_of_letter(word[0], found))) {
                level = found;
                return true;
            }
        } else {
            // A short word outside brackets decides nothing.
        }
    }
    return false;
}

takt::Status LevelSet::assign(const std::array<LevelInfo, kMaxLevels>& infos,
                              const std::array<Level, kMaxLevels>& order, const std::size_t count, const Level fallback,
                              const RemovedLevels removed) noexcept {
    if ((count == 0U) || (count > kMaxLevels)) {
        return takt::Status::kInvalidArgument;
    }
    std::array<bool, kMaxLevels> listed{};
    bool fallback_listed{false};
    for (std::size_t i{0U}; i < count; ++i) {
        const std::size_t id{level_index(order[i])};
        if ((id >= kMaxLevels) || listed[id] || !letters_only(infos[id].name.view(), kMaxLevelNameBytes) ||
            (infos[id].word_count > kMaxExtraLevelWords)) {
            return takt::Status::kInvalidArgument;
        }
        listed[id] = true;
        fallback_listed = fallback_listed || (order[i] == fallback);
    }
    if (!fallback_listed) {
        return takt::Status::kInvalidArgument;
    }
    // Every word of the listed levels: its owner and its text. Names of built-in levels are their own built-in
    // words, so a built-in level's name is not checked against parse_level()'s table.
    struct Word final {
        Level owner{Level::kInfo};
        std::string_view text;
        bool builtin_name{false};
    };
    std::vector<Word> words(kMaxLevels * (kMaxExtraLevelWords + 1U));
    std::size_t word_count{0U};
    for (std::size_t i{0U}; i < count; ++i) {
        const LevelInfo& described{infos[level_index(order[i])]};
        words[word_count] = Word{order[i], described.name.view(), is_builtin(order[i])};
        ++word_count;
        for (std::size_t w{0U}; w < described.word_count; ++w) {
            if (!letters_only(described.words[w].view(), kMaxLevelWordChars)) {
                return takt::Status::kInvalidArgument;
            }
            words[word_count] = Word{order[i], described.words[w].view(), false};
            ++word_count;
        }
    }
    for (std::size_t a{0U}; a < word_count; ++a) {
        // Against the built-in words of a listed built-in level (the built-in name of its own level excepted).
        Level builtin{Level::kInfo};
        if (!words[a].builtin_name && takt::is_ok(parse_level(words[a].text, builtin)) &&
            listed[level_index(builtin)]) {
            return takt::Status::kInvalidArgument;
        }
        for (std::size_t b{a + 1U}; b < word_count; ++b) {
            if (same_ignoring_case(words[a].text, words[b].text)) {
                return takt::Status::kInvalidArgument;
            }
        }
    }
    for (std::size_t id{0U}; id < kMaxLevels; ++id) {
        if (listed[id]) {
            infos_[id] = infos[id];
            infos_[id].name.clear();  // names are kept in upper case, words in lower case
            for (const char character : infos[id].name.view()) {
                // Cannot fail: as long as the name that it replaces.
                static_cast<void>(infos_[id].name.append(ascii_upper(character)));
            }
            for (std::size_t w{0U}; w < infos_[id].word_count; ++w) {
                takt::StaticString<kMaxLevelWordChars> lower{};
                for (const char character : infos[id].words[w].view()) {
                    // Cannot fail: as long as the word that it replaces.
                    static_cast<void>(lower.append(ascii_lower(character)));
                }
                infos_[id].words[w] = lower;
            }
        } else if (id < kLevelCount) {
            infos_[id] = builtin_level_info(level_from_index(id));
        } else {
            infos_[id] = LevelInfo{};
        }
    }
    order_ = order;
    size_ = count;
    default_ = fallback;
    removed_ = removed;
    return takt::Status::kOk;
}

}  // namespace logw
