/// @file level_file.cpp
/// @brief The levels file: parse_levels(), format_levels(), format_terminal_style(), load_levels(), save_levels()
///        (level_set.hpp). The line handling is the theme file's (theme_file.cpp).

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "app/parent_directory.hpp"
#include "logw/level/level_set.hpp"
#include "logw/view/style.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/whole_file.hpp"

namespace logw {
namespace {

constexpr std::string_view kWordsPrefix{"words."};
constexpr std::string_view kColorPrefix{"color."};
constexpr std::string_view kTerminalPrefix{"terminal."};
constexpr std::string_view kEmphasisPrefix{"emphasis."};

constexpr std::array<std::string_view, 17U> kColorNames{{
    "default",
    "black",
    "red",
    "green",
    "yellow",
    "blue",
    "magenta",
    "cyan",
    "white",
    "bright-black",
    "bright-red",
    "bright-green",
    "bright-yellow",
    "bright-blue",
    "bright-magenta",
    "bright-cyan",
    "bright-white",
}};

[[nodiscard]] constexpr bool is_trim_character(const char character) noexcept {
    return (character == ' ') || (character == '\t');
}

[[nodiscard]] std::string_view trim(const std::string_view text) noexcept {
    std::size_t begin{0U};
    while ((begin < text.size()) && is_trim_character(text[begin])) {
        ++begin;
    }
    std::size_t end{text.size()};
    while ((end > begin) && is_trim_character(text[end - 1U])) {
        --end;
    }
    return text.substr(begin, end - begin);
}

[[nodiscard]] constexpr char ascii_lower(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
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

[[nodiscard]] bool letters_only(const std::string_view text) noexcept {
    bool letters{!text.empty()};
    for (const char character : text) {
        letters = letters && is_ascii_letter(character);
    }
    return letters;
}

/// One line at a time: the '\n' split, the '\r' before it removed, the line trimmed.
[[nodiscard]] bool next_line(const std::string_view text, std::size_t& position, std::size_t& line_number,
                             std::string_view& line) noexcept {
    if (position >= text.size()) {
        return false;
    }
    ++line_number;
    const std::size_t newline{text.find('\n', position)};
    const bool has_newline{newline != std::string_view::npos};
    std::size_t end{has_newline ? newline : text.size()};
    if ((end > position) && (text[end - 1U] == '\r')) {
        --end;
    }
    line = trim(text.substr(position, end - position));
    position = has_newline ? (newline + 1U) : text.size();
    return true;
}

/// The `key = value` of a line. @return false if there is no '=', or the key or the value is empty.
[[nodiscard]] bool split_key_value(const std::string_view line, std::string_view& key,
                                   std::string_view& value) noexcept {
    const std::size_t equals{line.find('=')};
    if (equals == std::string_view::npos) {
        return false;
    }
    key = trim(line.substr(0U, equals));
    value = trim(line.substr(equals + 1U));
    return !key.empty() && !value.empty();
}

/// The text after @p prefix in @p key, or an empty view when it does not start with it.
[[nodiscard]] std::string_view after_prefix(const std::string_view key, const std::string_view prefix) noexcept {
    std::string_view rest{};
    if ((key.size() > prefix.size()) && (key.substr(0U, prefix.size()) == prefix)) {
        rest = key.substr(prefix.size());
    }
    return rest;
}

[[nodiscard]] bool is_builtin_name(const std::string_view name, Level& level) noexcept {
    bool found{false};
    for (std::size_t i{0U}; i < kLevelCount; ++i) {
        if (!found && same_ignoring_case(name, to_string(level_from_index(i)))) {
            level = level_from_index(i);
            found = true;
        }
    }
    return found;
}

[[nodiscard]] bool listed(const std::array<Level, kMaxLevels>& order, const std::size_t count,
                          const Level level) noexcept {
    bool found{false};
    for (std::size_t i{0U}; i < count; ++i) {
        found = found || (order[i] == level);
    }
    return found;
}

[[nodiscard]] bool find_level_by_name(const std::array<LevelInfo, kMaxLevels>& infos,
                                      const std::array<Level, kMaxLevels>& order, const std::size_t count,
                                      const std::string_view name, Level& level) noexcept {
    bool found{false};
    for (std::size_t i{0U}; i < count; ++i) {
        const Level candidate{order[i]};
        if (!found && same_ignoring_case(name, infos[level_index(candidate)].name.view())) {
            level = candidate;
            found = true;
        }
    }
    return found;
}

/// Whether @p word is already a name or a word of a listed level, or a built-in word of a listed built-in level.
[[nodiscard]] bool word_taken(const std::array<LevelInfo, kMaxLevels>& infos,
                              const std::array<Level, kMaxLevels>& order, const std::size_t count,
                              const std::string_view word) noexcept {
    bool taken{false};
    for (std::size_t i{0U}; i < count; ++i) {
        const LevelInfo& described{infos[level_index(order[i])]};
        taken = taken || same_ignoring_case(word, described.name.view());
        for (std::size_t w{0U}; (w < described.word_count) && (w < kMaxExtraLevelWords); ++w) {
            taken = taken || same_ignoring_case(word, described.words[w].view());
        }
    }
    Level builtin{Level::kInfo};
    if (!taken && takt::is_ok(parse_level(word, builtin))) {
        taken = listed(order, count, builtin);
    }
    return taken;
}

/// The value of a hexadecimal digit, or -1.
[[nodiscard]] int hex_digit(const char character) noexcept {
    int value{-1};
    if ((character >= '0') && (character <= '9')) {
        value = character - '0';
    } else if ((character >= 'a') && (character <= 'f')) {
        value = (character - 'a') + 10;
    } else if ((character >= 'A') && (character <= 'F')) {
        value = (character - 'A') + 10;
    } else {
        // Not a digit.
    }
    return value;
}

/// "#RRGGBB" into @p color. @return false if it is not that form.
[[nodiscard]] bool parse_color_value(const std::string_view value, LevelColor& color) noexcept {
    if ((value.size() != 7U) || (value[0U] != '#')) {
        return false;
    }
    std::uint32_t rgb{0U};
    for (std::size_t i{0U}; i < 6U; ++i) {
        const int digit{hex_digit(value[1U + i])};
        if (digit < 0) {
            return false;
        }
        rgb = (rgb << 4U) | static_cast<std::uint32_t>(digit);
    }
    color.set = true;
    color.rgb = rgb;
    return true;
}

[[nodiscard]] bool parse_color_name(const std::string_view name, Color& color) noexcept {
    bool found{false};
    for (std::size_t i{0U}; i < kColorNames.size(); ++i) {
        if (!found && same_ignoring_case(name, kColorNames[i])) {
            color = static_cast<Color>(i);
            found = true;
        }
    }
    return found;
}

[[nodiscard]] std::string_view color_name(const Color color) noexcept {
    const std::size_t index{static_cast<std::size_t>(color)};
    return (index < kColorNames.size()) ? kColorNames[index] : kColorNames[0U];
}

/// `<colour> [on <colour>] [bold] [dim]` into @p style. @return false if it is not that form.
[[nodiscard]] bool parse_terminal_style(const std::string_view value, Style& style) noexcept {
    std::array<std::string_view, 6U> tokens{};
    std::size_t token_count{0U};
    std::size_t position{0U};
    while (position < value.size()) {
        while ((position < value.size()) && is_trim_character(value[position])) {
            ++position;
        }
        const std::size_t begin{position};
        while ((position < value.size()) && !is_trim_character(value[position])) {
            ++position;
        }
        if (begin < position) {
            if (token_count >= tokens.size()) {
                return false;
            }
            tokens[token_count] = value.substr(begin, position - begin);
            ++token_count;
        }
    }
    if (token_count == 0U) {
        return false;
    }
    Style parsed{};
    if (!parse_color_name(tokens[0U], parsed.foreground)) {
        return false;
    }
    std::size_t index{1U};
    if ((index < token_count) && same_ignoring_case(tokens[index], "on")) {
        if ((index + 1U) >= token_count) {
            return false;
        }
        if (!parse_color_name(tokens[index + 1U], parsed.background)) {
            return false;
        }
        index += 2U;
    }
    if ((index < token_count) && same_ignoring_case(tokens[index], "bold")) {
        parsed.bold = true;
        ++index;
    }
    if ((index < token_count) && same_ignoring_case(tokens[index], "dim")) {
        parsed.dim = true;
        ++index;
    }
    style = parsed;
    return index == token_count;
}

[[nodiscard]] takt::Status parse_boolean(const std::string_view value, bool& result) noexcept {
    if (same_ignoring_case(value, "yes") || same_ignoring_case(value, "true") || same_ignoring_case(value, "on") ||
        (value == "1")) {
        result = true;
        return takt::Status::kOk;
    }
    if (same_ignoring_case(value, "no") || same_ignoring_case(value, "false") || same_ignoring_case(value, "off") ||
        (value == "0")) {
        result = false;
        return takt::Status::kOk;
    }
    return takt::Status::kInvalidArgument;
}

void append_hex(const std::uint32_t value, std::string& out) noexcept {
    constexpr std::string_view kDigits{"0123456789ABCDEF"};
    out.push_back(kDigits[(value >> 4U) & 0xFU]);
    out.push_back(kDigits[value & 0xFU]);
}

}  // namespace

takt::Status parse_levels(const std::string_view text, LevelSet& levels, std::size_t& error_line) noexcept {
    error_line = 0U;
    if (text.size() > kMaxLevelsFileBytes) {
        return takt::Status::kResourceLimit;
    }
    const auto described_levels{std::make_unique<std::array<LevelInfo, kMaxLevels>>()};  // too large for the stack
    std::array<LevelInfo, kMaxLevels>& infos{*described_levels};
    for (std::size_t i{0U}; i < kLevelCount; ++i) {
        infos[i] = builtin_level_info(level_from_index(i));
    }
    std::array<Level, kMaxLevels> order{};
    std::size_t count{0U};
    std::size_t custom_count{0U};
    // First pass: the `level` lines, so that every NAME is known before its other keys are read.
    std::size_t position{0U};
    std::size_t line_number{0U};
    std::string_view line{};
    while (next_line(text, position, line_number, line)) {
        if (line.empty() || (line.front() == '#')) {
            continue;
        }
        const std::size_t equals{line.find('=')};
        if (equals == std::string_view::npos) {
            continue;
        }
        if (trim(line.substr(0U, equals)) != "level") {
            continue;
        }
        const std::string_view value{trim(line.substr(equals + 1U))};
        if (value.empty()) {
            error_line = line_number;
            return takt::Status::kInvalidArgument;
        }
        if (value.size() > kMaxLevelNameBytes) {
            error_line = line_number;
            return takt::Status::kResourceLimit;
        }
        if (!letters_only(value)) {
            error_line = line_number;
            return takt::Status::kInvalidArgument;
        }
        if (count >= kMaxLevels) {
            error_line = line_number;
            return takt::Status::kResourceLimit;
        }
        Level id{Level::kInfo};
        const bool builtin{is_builtin_name(value, id)};
        if (!builtin) {
            // custom_level() has kMaxCustomLevels ids: one more would alias Level::kFatal.
            if (custom_count >= kMaxCustomLevels) {
                error_line = line_number;
                return takt::Status::kResourceLimit;
            }
            id = custom_level(custom_count);
            ++custom_count;
        }
        // A name is a word: it must differ from the names and words already there, and from the built-in words
        // of the built-in levels listed. A new built-in level's built-in words must differ from earlier names.
        bool duplicate{word_taken(infos, order, count, value)};
        if (builtin) {
            for (std::size_t i{0U}; i < count; ++i) {
                Level other{Level::kInfo};
                duplicate = duplicate || (takt::is_ok(parse_level(infos[level_index(order[i])].name.view(), other)) &&
                                          (other == id));
            }
        }
        if (duplicate) {
            error_line = line_number;
            return takt::Status::kInvalidArgument;
        }
        // Cannot fail: its length was checked above.
        static_cast<void>(infos[level_index(id)].name.assign(value));
        order[count] = id;
        ++count;
    }
    if (count == 0U) {
        error_line = 0U;
        return takt::Status::kInvalidArgument;
    }
    // Second pass: every other key. The levels' names are all known now.
    std::array<bool, kMaxLevels> color_seen{};
    std::array<bool, kMaxLevels> terminal_seen{};
    std::array<bool, kMaxLevels> emphasis_seen{};
    bool default_seen{false};
    bool removed_seen{false};
    Level parsed_default{Level::kInfo};
    RemovedLevels parsed_removed{RemovedLevels::kHide};
    position = 0U;
    line_number = 0U;
    while (next_line(text, position, line_number, line)) {
        if (line.empty() || (line.front() == '#')) {
            continue;
        }
        std::string_view key{};
        std::string_view value{};
        if (!split_key_value(line, key, value)) {
            error_line = line_number;
            return takt::Status::kInvalidArgument;
        }
        if (key == "level") {
            continue;
        }
        if (key == "default") {
            if (default_seen || !find_level_by_name(infos, order, count, value, parsed_default)) {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            default_seen = true;
            continue;
        }
        if (key == "removed") {
            if (removed_seen) {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            if (same_ignoring_case(value, "hide")) {
                parsed_removed = RemovedLevels::kHide;
            } else if (same_ignoring_case(value, "default")) {
                parsed_removed = RemovedLevels::kDefault;
            } else {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            removed_seen = true;
            continue;
        }
        std::string_view name{};
        Level id{Level::kInfo};
        const std::string_view words_name{after_prefix(key, kWordsPrefix)};
        const std::string_view color_level{after_prefix(key, kColorPrefix)};
        const std::string_view terminal_level{after_prefix(key, kTerminalPrefix)};
        const std::string_view emphasis_level{after_prefix(key, kEmphasisPrefix)};
        if (!words_name.empty()) {
            name = words_name;
        } else if (!color_level.empty()) {
            name = color_level;
        } else if (!terminal_level.empty()) {
            name = terminal_level;
        } else if (!emphasis_level.empty()) {
            name = emphasis_level;
        } else {
            error_line = line_number;
            return takt::Status::kInvalidArgument;
        }
        if (!find_level_by_name(infos, order, count, name, id)) {
            error_line = line_number;
            return takt::Status::kInvalidArgument;
        }
        LevelInfo& described{infos[level_index(id)]};
        if (!words_name.empty()) {
            std::size_t begin{0U};
            while (begin <= value.size()) {
                const std::size_t comma{value.find(',', begin)};
                const std::size_t end{(comma == std::string_view::npos) ? value.size() : comma};
                const std::string_view word{trim(value.substr(begin, end - begin))};
                if (word.empty()) {
                    error_line = line_number;
                    return takt::Status::kInvalidArgument;
                }
                if (word.size() > kMaxLevelWordChars) {
                    error_line = line_number;
                    return takt::Status::kResourceLimit;
                }
                if (!letters_only(word)) {
                    error_line = line_number;
                    return takt::Status::kInvalidArgument;
                }
                if (described.word_count >= kMaxExtraLevelWords) {
                    error_line = line_number;
                    return takt::Status::kResourceLimit;
                }
                if (word_taken(infos, order, count, word)) {
                    error_line = line_number;
                    return takt::Status::kInvalidArgument;
                }
                // Cannot fail: its length was checked above.
                static_cast<void>(described.words[described.word_count].assign(word));
                ++described.word_count;
                if (comma == std::string_view::npos) {
                    break;
                }
                begin = comma + 1U;
            }
        } else if (!color_level.empty()) {
            LevelColor color{};
            if (color_seen[level_index(id)] || !parse_color_value(value, color)) {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            described.color = color;
            color_seen[level_index(id)] = true;
        } else if (!terminal_level.empty()) {
            Style style{};
            if (terminal_seen[level_index(id)] || !parse_terminal_style(value, style)) {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            described.style = style;
            terminal_seen[level_index(id)] = true;
        } else {
            bool emphasis{false};
            if (emphasis_seen[level_index(id)] || !takt::is_ok(parse_boolean(value, emphasis))) {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            described.emphasis = emphasis;
            emphasis_seen[level_index(id)] = true;
        }
    }
    Level fallback{order[0U]};
    for (std::size_t i{0U}; i < count; ++i) {
        if (order[i] == Level::kInfo) {
            fallback = Level::kInfo;
        }
    }
    if (default_seen) {
        fallback = parsed_default;
    }
    return levels.assign(infos, order, count, fallback, parsed_removed);
}

void format_levels(const LevelSet& levels, std::string& out) noexcept {
    out.clear();
    out.append("# logwerk levels, lowest to highest\n");
    for (std::size_t i{0U}; i < levels.size(); ++i) {
        out.append("level = ");
        out.append(levels.name(levels.at(i)));
        out.push_back('\n');
    }
    for (std::size_t i{0U}; i < levels.size(); ++i) {
        const Level level{levels.at(i)};
        const LevelInfo& described{levels.info(level)};
        if (described.word_count > 0U) {
            out.append("words.");
            out.append(described.name.view());
            out.append(" = ");
            for (std::size_t w{0U}; w < described.word_count; ++w) {
                if (w > 0U) {
                    out.append(", ");
                }
                out.append(described.words[w].view());
            }
            out.push_back('\n');
        }
        if (described.color.set) {
            out.append("color.");
            out.append(described.name.view());
            out.append(" = #");
            append_hex((described.color.rgb >> 16U) & 0xFFU, out);
            append_hex((described.color.rgb >> 8U) & 0xFFU, out);
            append_hex(described.color.rgb & 0xFFU, out);
            out.push_back('\n');
        }
        const Style default_style{is_builtin(level) ? level_style(level) : kPlainStyle};
        if (described.style != default_style) {
            out.append("terminal.");
            out.append(described.name.view());
            out.append(" = ");
            out.append(format_terminal_style(described.style));
            out.push_back('\n');
        }
        const bool default_emphasis{(level == Level::kError) || (level == Level::kFatal)};
        if (described.emphasis != default_emphasis) {
            out.append("emphasis.");
            out.append(described.name.view());
            out.append(described.emphasis ? " = yes\n" : " = no\n");
        }
    }
    out.append("default = ");
    out.append(levels.name(levels.default_level()));
    out.push_back('\n');
    out.append("removed = ");
    out.append((levels.removed() == RemovedLevels::kDefault) ? "default\n" : "hide\n");
}

std::string format_terminal_style(const Style& style) noexcept {
    std::string out{color_name(style.foreground)};
    if (style.background != Color::kDefault) {
        out.append(" on ");
        out.append(color_name(style.background));
    }
    if (style.bold) {
        out.append(" bold");
    }
    if (style.dim) {
        out.append(" dim");
    }
    return out;
}

takt::Status load_levels(const char* const path, LevelSet& levels, std::size_t& error_line) noexcept {
    error_line = 0U;
    std::vector<char> buffer(kMaxLevelsFileBytes + 1U);  // too large for the stack
    const takt::Result<std::size_t> count{takt::read_text_file(path, buffer)};
    if (!count.has_value()) {
        return (count.status() == takt::Status::kOutOfRange) ? takt::Status::kResourceLimit : count.status();
    }
    return parse_levels(std::string_view{buffer.data(), count.value()}, levels, error_line);
}

takt::Status save_levels(const char* const path, const LevelSet& levels) noexcept {
    if (path == nullptr) {
        return takt::Status::kInvalidArgument;
    }
    create_parent_directories(path);
    std::string text{};
    format_levels(levels, text);
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text's bytes as unsigned char, which may alias any object.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): unsigned char may alias any object
    const takt::Span<const std::uint8_t> bytes{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
    return takt::write_file(path, bytes, 0x1A4U);
}

}  // namespace logw
