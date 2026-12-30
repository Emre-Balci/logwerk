// gdb_mi.hpp: gdb's machine interface read a line at a time. Text only.
#include "logw/terminal/gdb_mi.hpp"
#include "takt/numeric/integer.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace logw {

namespace {

constexpr std::string_view kPrompt{"(gdb)"};

[[nodiscard]] bool is_digit(const char character) noexcept {
    return character >= '0' && character <= '9';
}

[[nodiscard]] bool is_letter(const char character) noexcept {
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
}

[[nodiscard]] bool is_class_character(const char character) noexcept {
    return is_letter(character) || is_digit(character) || character == '-' || character == '_';
}

[[nodiscard]] bool is_name_character(const char character) noexcept {
    return is_class_character(character) || character == '.';
}

[[nodiscard]] bool is_octal_digit(const char character) noexcept {
    return character >= '0' && character <= '7';
}

/// One left-to-right scan of an MI record; the tuples and lists open at once are an explicit stack.
class MiParser final {
public:
    MiParser(const std::string_view line, MiRecord& record) noexcept : line_{line}, record_{record} {}

    [[nodiscard]] takt::Status parse() noexcept {
        if (!line_.empty() && line_.back() == '\r') {
            line_.remove_suffix(1U);
        }
        if (line_.empty()) {
            return takt::Status::kInvalidArgument;
        }
        if (line_.size() >= kPrompt.size() && line_.substr(0U, kPrompt.size()) == kPrompt) {
            return parse_prompt();
        }
        switch (line_[0U]) {
            case '~':
                return parse_stream(MiRecordKind::kConsole);
            case '@':
                return parse_stream(MiRecordKind::kTarget);
            case '&':
                return parse_stream(MiRecordKind::kLog);
            default:
                return parse_result();
        }
    }

private:
    [[nodiscard]] takt::Status parse_prompt() noexcept {
        for (std::size_t index{kPrompt.size()}; index < line_.size(); ++index) {
            if (line_[index] != ' ') {
                return takt::Status::kInvalidArgument;
            }
        }
        return takt::Status::kOk;
    }

    [[nodiscard]] takt::Status parse_stream(const MiRecordKind kind) noexcept {
        record_.kind = kind;
        position_ = 1U;
        std::string text{};
        const takt::Status status{parse_c_string(text)};
        if (status != takt::Status::kOk) {
            return status;
        }
        record_.text = std::move(text);
        return takt::Status::kOk;
    }

    [[nodiscard]] takt::Status parse_result() noexcept {
        const takt::Status token_status{parse_token_and_marker()};
        if (token_status != takt::Status::kOk) {
            return token_status;
        }
        if (record_.nodes.size() >= kMaxMiNodes) {
            return takt::Status::kResourceLimit;
        }
        MiNode root{};
        root.kind = MiValueKind::kTuple;
        record_.nodes.push_back(std::move(root));

        const takt::Status class_status{parse_class()};
        if (class_status != takt::Status::kOk) {
            return class_status;
        }

        if (position_ < line_.size()) {
            if (line_[position_] == ',') {
                ++position_;
                if (position_ >= line_.size()) {
                    return takt::Status::kInvalidArgument;
                }
            } else {
                if (line_[position_] == '}' || line_[position_] == ']') {
                    return takt::Status::kInvalidArgument;
                }
                return takt::Status::kOk;  // Trailing text that is not a ',' is ignored.
            }
        }

        return parse_entries();
    }

    [[nodiscard]] takt::Status parse_token_and_marker() noexcept {
        const std::size_t start{position_};
        while (position_ < line_.size() && is_digit(line_[position_])) {
            ++position_;
        }
        const std::size_t digits{position_ - start};
        if (digits > 18U) {
            return takt::Status::kInvalidArgument;
        }
        if (digits > 0U) {
            std::int64_t token{0};
            for (std::size_t index{start}; index < position_; ++index) {
                token = (token * 10) + static_cast<std::int64_t>(line_[index] - '0');
            }
            record_.token = token;
        }
        if (position_ >= line_.size()) {
            return takt::Status::kInvalidArgument;
        }

        const char marker{line_[position_]};
        switch (marker) {
            case '^':
                record_.kind = MiRecordKind::kResult;
                break;
            case '*':
                record_.kind = MiRecordKind::kExec;
                break;
            case '+':
                record_.kind = MiRecordKind::kStatus;
                break;
            case '=':
                record_.kind = MiRecordKind::kNotify;
                break;
            default:
                return takt::Status::kInvalidArgument;
        }
        ++position_;
        return takt::Status::kOk;
    }

    [[nodiscard]] takt::Status parse_class() noexcept {
        const std::size_t start{position_};
        while (position_ < line_.size() && is_class_character(line_[position_])) {
            ++position_;
        }
        const std::size_t length{position_ - start};
        if (length == 0U || length > kMaxMiNameBytes) {
            return takt::Status::kInvalidArgument;
        }
        record_.klass.assign(line_.substr(start, length));
        return takt::Status::kOk;
    }

    [[nodiscard]] takt::Status parse_entries() noexcept {
        bool expecting_entry{true};
        while (position_ < line_.size()) {
            const char current{line_[position_]};
            if (expecting_entry) {
                if (current == ',' || current == '}' || current == ']') {
                    return takt::Status::kInvalidArgument;
                }
                bool opened{false};
                const takt::Status status{parse_entry(opened)};
                if (status != takt::Status::kOk) {
                    return status;
                }
                expecting_entry = opened;
            } else if (current == ',') {
                ++position_;
                if (position_ >= line_.size()) {
                    return takt::Status::kInvalidArgument;
                }
                expecting_entry = true;
            } else if (current == '}' || current == ']') {
                if (depth_ == 0U) {
                    return takt::Status::kInvalidArgument;
                }
                const bool is_tuple{record_.nodes[stack_[depth_ - 1U]].kind == MiValueKind::kTuple};
                if ((current == '}') != is_tuple) {
                    return takt::Status::kInvalidArgument;
                }
                --depth_;
                ++position_;
            } else if (depth_ == 0U) {
                return takt::Status::kOk;  // Trailing text after a complete record is ignored.
            } else {
                return takt::Status::kInvalidArgument;
            }
        }
        return depth_ == 0U ? takt::Status::kOk : takt::Status::kInvalidArgument;
    }

    [[nodiscard]] takt::Status parse_entry(bool& opened) noexcept {
        opened = false;
        const char first{line_[position_]};
        if (first == '"' || first == '{' || first == '[') {
            return parse_value(std::string_view{}, opened);
        }

        const std::size_t start{position_};
        while (position_ < line_.size() && is_name_character(line_[position_])) {
            ++position_;
        }
        const std::size_t length{position_ - start};
        if (length == 0U || length > kMaxMiNameBytes) {
            return takt::Status::kInvalidArgument;
        }
        if (position_ >= line_.size() || line_[position_] != '=') {
            return takt::Status::kInvalidArgument;
        }
        const std::string_view name{line_.substr(start, length)};
        ++position_;
        if (position_ >= line_.size()) {
            return takt::Status::kInvalidArgument;
        }
        return parse_value(name, opened);
    }

    [[nodiscard]] takt::Status parse_value(const std::string_view name, bool& opened) noexcept {
        opened = false;
        const char first{line_[position_]};
        if (first == '"') {
            std::string text{};
            const takt::Status status{parse_c_string(text)};
            if (status != takt::Status::kOk) {
                return status;
            }
            std::uint32_t index{kNoMiNode};
            const takt::Status added{append_node(MiValueKind::kString, name, index)};
            if (added != takt::Status::kOk) {
                return added;
            }
            record_.nodes[index].text = std::move(text);
            return takt::Status::kOk;
        }
        if (first == '{' || first == '[') {
            return open_container(first == '{' ? MiValueKind::kTuple : MiValueKind::kList, name, opened);
        }
        return takt::Status::kInvalidArgument;
    }

    [[nodiscard]] takt::Status open_container(const MiValueKind kind, const std::string_view name,
                                              bool& opened) noexcept {
        opened = false;
        if (depth_ >= kMaxMiDepth) {
            return takt::Status::kResourceLimit;
        }
        std::uint32_t index{kNoMiNode};
        const takt::Status added{append_node(kind, name, index)};
        if (added != takt::Status::kOk) {
            return added;
        }
        ++position_;

        const char closer{kind == MiValueKind::kTuple ? '}' : ']'};
        if (position_ < line_.size() && line_[position_] == closer) {
            ++position_;
            return takt::Status::kOk;
        }

        stack_[depth_] = index;
        last_child_[depth_] = kNoMiNode;
        ++depth_;
        opened = true;
        return takt::Status::kOk;
    }

    [[nodiscard]] takt::Status append_node(const MiValueKind kind, const std::string_view name,
                                           std::uint32_t& index) noexcept {
        if (record_.nodes.size() >= kMaxMiNodes) {
            return takt::Status::kResourceLimit;
        }
        MiNode node{};
        node.kind = kind;
        node.name.assign(name);
        index = takt::saturating_narrow<std::uint32_t>(record_.nodes.size());
        record_.nodes.push_back(std::move(node));
        link_node(index);
        return takt::Status::kOk;
    }

    void link_node(const std::uint32_t index) noexcept {
        std::uint32_t& last{depth_ == 0U ? root_last_child_ : last_child_[depth_ - 1U]};
        if (last == kNoMiNode) {
            MiNode& parent{record_.nodes[depth_ == 0U ? 0U : stack_[depth_ - 1U]]};
            parent.first_child = index;
        } else {
            record_.nodes[last].next = index;
        }
        last = index;
    }

    [[nodiscard]] takt::Status parse_c_string(std::string& text) noexcept {
        if (position_ >= line_.size() || line_[position_] != '"') {
            return takt::Status::kInvalidArgument;
        }
        ++position_;
        while (position_ < line_.size()) {
            const char character{line_[position_]};
            ++position_;
            if (character == '"') {
                return takt::Status::kOk;
            }
            if (character != '\\') {
                text.push_back(character);
                continue;
            }
            if (position_ >= line_.size()) {
                return takt::Status::kInvalidArgument;
            }
            const char escaped{line_[position_]};
            ++position_;
            switch (escaped) {
                case 'n':
                    text.push_back('\n');
                    break;
                case 't':
                    text.push_back('\t');
                    break;
                case 'r':
                    text.push_back('\r');
                    break;
                case '"':
                case '\\':
                case '\'':
                    text.push_back(escaped);
                    break;
                default:
                    if (is_octal_digit(escaped)) {
                        std::uint32_t value{static_cast<std::uint32_t>(escaped - '0')};
                        std::size_t extra{0U};
                        while (extra < 2U && position_ < line_.size() && is_octal_digit(line_[position_])) {
                            value = (value * 8U) + static_cast<std::uint32_t>(line_[position_] - '0');
                            ++position_;
                            ++extra;
                        }
                        text.push_back(static_cast<char>(value & 0xFFU));
                    } else {
                        text.push_back(escaped);
                    }
                    break;
            }
        }
        return takt::Status::kInvalidArgument;
    }

    std::string_view line_{};
    MiRecord& record_;
    std::size_t position_{0U};
    std::array<std::uint32_t, kMaxMiDepth> stack_{};
    std::array<std::uint32_t, kMaxMiDepth> last_child_{};
    std::size_t depth_{0U};
    std::uint32_t root_last_child_{kNoMiNode};
};

}  // namespace

takt::Status parse_mi_record(const std::string_view line, MiRecord& record) noexcept {
    record = MiRecord{};
    if (line.size() > kMaxMiLineBytes) {
        return takt::Status::kResourceLimit;
    }
    MiRecord parsed{};
    MiParser parser{line, parsed};
    const takt::Status status{parser.parse()};
    if (status != takt::Status::kOk) {
        return status;
    }
    record = std::move(parsed);
    return takt::Status::kOk;
}

std::uint32_t mi_child(const MiRecord& record, const std::uint32_t node, const std::string_view name) noexcept {
    if (node >= record.nodes.size() || record.nodes[node].kind == MiValueKind::kString) {
        return kNoMiNode;
    }
    std::uint32_t child{record.nodes[node].first_child};
    for (std::size_t count{0U}; child != kNoMiNode && count < record.nodes.size(); ++count) {
        if (child >= record.nodes.size()) {
            return kNoMiNode;
        }
        if (record.nodes[child].name == name) {
            return child;
        }
        child = record.nodes[child].next;
    }
    return kNoMiNode;
}

std::string_view mi_text(const MiRecord& record, const std::uint32_t node, const std::string_view name) noexcept {
    const std::uint32_t child{mi_child(record, node, name)};
    if (child == kNoMiNode || record.nodes[child].kind != MiValueKind::kString) {
        return std::string_view{};
    }
    return record.nodes[child].text;
}

std::vector<std::uint32_t> mi_children(const MiRecord& record, const std::uint32_t node) noexcept {
    std::vector<std::uint32_t> children{};
    if (node >= record.nodes.size() || record.nodes[node].kind == MiValueKind::kString) {
        return children;
    }
    std::uint32_t child{record.nodes[node].first_child};
    for (std::size_t count{0U}; child != kNoMiNode && count < record.nodes.size(); ++count) {
        if (child >= record.nodes.size()) {
            break;
        }
        children.push_back(child);
        child = record.nodes[child].next;
    }
    return children;
}

std::string mi_quote(const std::string_view text) noexcept {
    std::string quoted{"\""};
    for (const char character : text) {
        switch (character) {
            case '\\':
                quoted += "\\\\";
                break;
            case '"':
                quoted += "\\\"";
                break;
            case '\n':
                quoted += "\\n";
                break;
            case '\r':
                quoted += "\\r";
                break;
            case '\t':
                quoted += "\\t";
                break;
            default:
                quoted.push_back(character);
                break;
        }
    }
    quoted.push_back('"');
    return quoted;
}

}  // namespace logw
