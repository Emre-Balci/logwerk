#include "logw/log/line_format.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "takt/file/whole_file.hpp"

namespace logw {
namespace {

constexpr std::string_view kLevelKeyPrefix{"level."};

struct FieldName final {
    std::string_view name;
    PatternPart part;
};

constexpr std::array<FieldName, 4U> kFieldNames{{
    {"time", PatternPart::kTime},
    {"level", PatternPart::kLevel},
    {"message", PatternPart::kMessage},
    {"skip", PatternPart::kSkip},
}};

[[nodiscard]] constexpr bool is_trim_character(const char character) noexcept {
    return (character == ' ') || (character == '\t');
}

[[nodiscard]] constexpr char ascii_lower(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
}

[[nodiscard]] bool equals_ignore_ascii_case(const std::string_view left, const std::string_view right) noexcept {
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

[[nodiscard]] bool has_prefix(const std::string_view text, const std::string_view prefix) noexcept {
    return (text.size() >= prefix.size()) && (text.substr(0U, prefix.size()) == prefix);
}

[[nodiscard]] constexpr bool is_column_name_character(const char character) noexcept {
    return ((character >= 'a') && (character <= 'z')) || ((character >= 'A') && (character <= 'Z')) ||
           ((character >= '0') && (character <= '9')) || (character == '_') || (character == '-') || (character == '.');
}

/// What a field's name is: one of the four fields, or a column (@p column set to its number, the name added to
/// @p names when it is new). The rules are line_format.hpp's, "Patterns".
/// @return kOk; kInvalidArgument for a name that is neither, or a field's name in another case;
///         kResourceLimit for a new column past kMaxColumns.
[[nodiscard]] takt::Status field_from_name(const std::string_view name, std::vector<std::string>& names,
                                           PatternPart& part, std::uint8_t& column) noexcept {
    for (const FieldName& field : kFieldNames) {
        if (name == field.name) {
            part = field.part;
            return takt::Status::kOk;
        }
        if (equals_ignore_ascii_case(name, field.name)) {
            return takt::Status::kInvalidArgument;
        }
    }
    if (name.empty() || (name.size() > kMaxColumnNameBytes)) {
        return takt::Status::kInvalidArgument;
    }
    for (const char character : name) {
        if (!is_column_name_character(character)) {
            return takt::Status::kInvalidArgument;
        }
    }
    part = PatternPart::kColumn;
    for (std::size_t i{0U}; i < names.size(); ++i) {
        if (names[i] == name) {
            column = static_cast<std::uint8_t>(i);
            return takt::Status::kOk;
        }
    }
    if (names.size() >= kMaxColumns) {
        return takt::Status::kResourceLimit;
    }
    column = static_cast<std::uint8_t>(names.size());
    names.emplace_back(name);
    return takt::Status::kOk;
}

/// Parses a `format` line's value (line_format.hpp, "Patterns"). A new column's name is added to @p column_names
/// only when the whole pattern is valid.
/// @return kOk; kInvalidArgument for a syntax error; kResourceLimit for more than kMaxColumns columns.
[[nodiscard]] takt::Status parse_pattern(const std::string_view text, Pattern& pattern,
                                         std::vector<std::string>& column_names) noexcept {
    Pattern result{};
    std::vector<std::string> names{column_names};
    std::array<bool, kMaxColumns> used{};
    std::string literal{};
    literal.reserve(text.size());
    std::size_t level_count{0U};
    std::size_t message_count{0U};
    bool after_field{false};
    std::size_t position{0U};
    while (position < text.size()) {
        const char character{text[position]};
        if (character == '{') {
            if (((position + 1U) < text.size()) && (text[position + 1U] == '{')) {
                literal.push_back('{');
                after_field = false;
                position += 2U;
                continue;
            }
            const std::size_t close{text.find('}', position + 1U)};
            if (close == std::string_view::npos) {
                return takt::Status::kInvalidArgument;
            }
            PatternPart part{PatternPart::kLiteral};
            std::uint8_t column{0U};
            const takt::Status named{
                field_from_name(text.substr(position + 1U, close - position - 1U), names, part, column)};
            if (!takt::is_ok(named)) {
                return named;
            }
            if (after_field) {
                return takt::Status::kInvalidArgument;
            }
            if (part == PatternPart::kColumn) {
                if (used[column]) {
                    return takt::Status::kInvalidArgument;  // The same column twice in one pattern.
                }
                used[column] = true;
            }
            if (part == PatternPart::kLevel) {
                ++level_count;
            } else if (part == PatternPart::kMessage) {
                ++message_count;
            }
            if (!literal.empty()) {
                result.parts.push_back(PatternPart::kLiteral);
                result.literals.push_back(std::move(literal));
                result.columns.push_back(0U);
                literal.clear();
            }
            result.parts.push_back(part);
            result.literals.emplace_back();
            result.columns.push_back(column);
            after_field = true;
            position = close + 1U;
        } else if (character == '}') {
            if (((position + 1U) < text.size()) && (text[position + 1U] == '}')) {
                literal.push_back('}');
                after_field = false;
                position += 2U;
                continue;
            }
            return takt::Status::kInvalidArgument;
        } else {
            literal.push_back(character);
            after_field = false;
            ++position;
        }
    }
    if (!literal.empty()) {
        result.parts.push_back(PatternPart::kLiteral);
        result.literals.push_back(std::move(literal));
        result.columns.push_back(0U);
    }
    if ((level_count != 1U) || (message_count > 1U)) {
        return takt::Status::kInvalidArgument;
    }
    pattern = std::move(result);
    column_names = std::move(names);
    return takt::Status::kOk;
}

[[nodiscard]] takt::Status add_level_words(const std::string_view value, const Level level,
                                           LineFormat& format) noexcept {
    std::vector<std::string>& words{format.level_words[level_index(level)]};
    std::size_t start{0U};
    while (start <= value.size()) {
        const std::size_t comma{value.find(',', start)};
        const std::size_t end{(comma == std::string_view::npos) ? value.size() : comma};
        const std::string_view word{trim(value.substr(start, end - start))};
        if (word.empty() || (word.size() > kMaxLevelWordBytes)) {
            return takt::Status::kInvalidArgument;
        }
        for (const char character : word) {
            if (is_trim_character(character)) {
                return takt::Status::kInvalidArgument;
            }
        }
        for (const std::vector<std::string>& level_words : format.level_words) {
            for (const std::string& existing : level_words) {
                if (equals_ignore_ascii_case(word, existing)) {
                    return takt::Status::kInvalidArgument;
                }
            }
        }
        if (words.size() >= kMaxLevelWords) {
            return takt::Status::kResourceLimit;
        }
        words.emplace_back(word);
        if (comma == std::string_view::npos) {
            break;
        }
        start = comma + 1U;
    }
    return takt::Status::kOk;
}

[[nodiscard]] bool level_of_word(const LineFormat& format, const LevelSet& levels, const std::string_view word,
                                 Level& level) noexcept {
    for (std::size_t index{0U}; index < format.level_words.size(); ++index) {
        for (const std::string& existing : format.level_words[index]) {
            if (equals_ignore_ascii_case(word, existing)) {
                level = level_from_index(index);
                return true;
            }
        }
    }
    return levels.find(word, level);
}

[[nodiscard]] std::string_view literal_at(const Pattern& pattern, const std::size_t index) noexcept {
    return (index < pattern.literals.size()) ? std::string_view{pattern.literals[index]} : std::string_view{};
}

[[nodiscard]] bool match_pattern(const LineFormat& format, const LevelSet& levels, const Pattern& pattern,
                                 const std::string_view line, ReadLine& read) noexcept {
    std::size_t position{0U};
    Level level{Level::kInfo};
    std::string_view message{};
    ColumnViews columns{};
    bool has_level{false};
    bool has_message{false};
    for (std::size_t i{0U}; i < pattern.parts.size(); ++i) {
        const PatternPart part{pattern.parts[i]};
        if (part == PatternPart::kLiteral) {
            const std::string_view literal{literal_at(pattern, i)};
            if ((literal.size() > (line.size() - position)) || (line.substr(position, literal.size()) != literal)) {
                return false;
            }
            position += literal.size();
            continue;
        }
        std::string_view text{};
        if (((i + 1U) < pattern.parts.size()) && (pattern.parts[i + 1U] == PatternPart::kLiteral)) {
            const std::string_view delimiter{literal_at(pattern, i + 1U)};
            const std::size_t found{line.find(delimiter, position)};
            if (found == std::string_view::npos) {
                return false;
            }
            text = line.substr(position, found - position);
            position = found;
        } else if ((i + 1U) == pattern.parts.size()) {
            text = line.substr(position);
            position = line.size();
        } else {
            return false;
        }
        if (((part == PatternPart::kTime) || (part == PatternPart::kLevel)) && text.empty()) {
            return false;
        }
        if (part == PatternPart::kLevel) {
            if (!level_of_word(format, levels, trim(text), level)) {
                return false;
            }
            has_level = true;
        } else if (part == PatternPart::kMessage) {
            message = trim(text);
            has_message = true;
        } else if ((part == PatternPart::kColumn) && (i < pattern.columns.size()) &&
                   (pattern.columns[i] < kMaxColumns)) {
            columns[pattern.columns[i]] = trim(text);
        } else {
            // {time} and {skip}: matched and ignored.
        }
    }
    if (!has_level || (position != line.size())) {
        return false;
    }
    read = ReadLine{level, has_message ? message : line, true, columns};
    return true;
}

}  // namespace

takt::Status parse_line_format(const std::string_view text, LineFormat& format, std::size_t& error_line,
                               const LevelSet& levels) noexcept {
    error_line = 0U;
    if (text.size() > kMaxFormatFileBytes) {
        return takt::Status::kResourceLimit;
    }
    const auto parsed_format{std::make_unique<LineFormat>()};  // too large for the stack
    LineFormat& result{*parsed_format};
    result.levels = levels;
    bool has_format{false};
    std::size_t line_number{0U};
    std::size_t position{0U};
    while (position < text.size()) {
        ++line_number;
        const std::size_t newline{text.find('\n', position)};
        const bool has_newline{newline != std::string_view::npos};
        std::size_t end{has_newline ? newline : text.size()};
        if ((end > position) && (text[end - 1U] == '\r')) {
            --end;
        }
        const std::string_view line{trim(text.substr(position, end - position))};
        if (!line.empty() && (line[0U] != '#')) {
            const std::size_t equals{line.find('=')};
            if (equals == std::string_view::npos) {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            const std::string_view key{trim(line.substr(0U, equals))};
            const std::string_view value{trim(line.substr(equals + 1U))};
            if (key.empty() || value.empty()) {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
            if (key == "format") {
                if (result.patterns.size() >= kMaxFormatPatterns) {
                    error_line = line_number;
                    return takt::Status::kResourceLimit;
                }
                if (value.size() > kMaxPatternBytes) {
                    error_line = line_number;
                    return takt::Status::kResourceLimit;
                }
                Pattern pattern{};
                const takt::Status parsed{parse_pattern(value, pattern, result.column_names)};
                if (!takt::is_ok(parsed)) {
                    error_line = line_number;
                    return parsed;
                }
                result.patterns.push_back(std::move(pattern));
                has_format = true;
            } else if (has_prefix(key, kLevelKeyPrefix)) {
                Level level{Level::kInfo};
                if (!levels.find(key.substr(kLevelKeyPrefix.size()), level)) {
                    error_line = line_number;
                    return takt::Status::kInvalidArgument;
                }
                const takt::Status status{add_level_words(value, level, result)};
                if (!takt::is_ok(status)) {
                    error_line = line_number;
                    return status;
                }
            } else {
                error_line = line_number;
                return takt::Status::kInvalidArgument;
            }
        }
        if (!has_newline) {
            break;
        }
        position = newline + 1U;
    }
    if (!has_format) {
        return takt::Status::kInvalidArgument;
    }
    format = std::move(result);
    return takt::Status::kOk;
}

takt::Status load_line_format(const char* const path, LineFormat& format, std::size_t& error_line,
                              const LevelSet& levels) noexcept {
    std::vector<char> buffer(kMaxFormatFileBytes + 1U);  // too large for the stack
    const takt::Result<std::size_t> count{takt::read_text_file(path, buffer)};
    if (!count.has_value()) {
        error_line = 0U;
        return (count.status() == takt::Status::kOutOfRange) ? takt::Status::kResourceLimit : count.status();
    }
    return parse_line_format(std::string_view{buffer.data(), count.value()}, format, error_line, levels);
}

ReadLine read_line(const LineFormat& format, const std::string_view line) noexcept {
    const LevelSet& levels{format.levels};
    for (const Pattern& pattern : format.patterns) {
        ReadLine read{};
        if (match_pattern(format, levels, pattern, line, read)) {
            return read;
        }
    }
    Level level{levels.default_level()};
    // Without a level word, level stays the default one.
    static_cast<void>(levels.detect(line, level));
    return ReadLine{level, line, false};
}

}  // namespace logw
