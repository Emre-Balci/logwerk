#include "logw/terminal/browse.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/log/autosave.hpp"
#include "logw/log/columns.hpp"
#include "logw/log/export.hpp"
#include "logw/text/sanitize.hpp"
#include "takt/file/file.hpp"

namespace logw {
namespace {

constexpr std::string_view kCursor{"\xE2\x96\x88"};     // U+2588, the prompt's cursor.
constexpr std::string_view kSeparator{"  \xC2\xB7  "};  // "  ·  " between the parts of the status.
constexpr std::string_view kHelp{
    "/ search  n N older/newer match  f filter by it  c case  x filter out  X undo it  1-9 levels  0 all  "
    "e export  Up Down PgUp PgDn Home End scroll  Esc clear search  q quit"};

/// Removes the last code point of @p text. Bounded: a code point has at most 4 bytes.
void remove_last_character(std::string& text) noexcept {
    std::size_t removed{0U};
    while (!text.empty() && (removed < 4U)) {
        const auto byte{static_cast<std::uint8_t>(text.back())};
        text.pop_back();
        ++removed;
        if ((byte & 0xC0U) != 0x80U) {
            break;  // The first byte of the code point.
        }
    }
}

void append_part(std::string& status, const std::string_view part) noexcept {
    if (!status.empty()) {
        status.append(kSeparator);
    }
    status.append(part);
}

/// The places a filter out word can be looked for in @p store's lines: anywhere, the message, each column.
std::size_t place_count(const LogStore& store) noexcept {
    const std::size_t columns{store.column_names().size()};
    return 2U + ((columns < kMaxColumns) ? columns : kMaxColumns);
}

/// A place's FilterField: 0 anywhere, 1 the message, 2 or more a column.
FilterField place_field(const std::size_t place) noexcept {
    FilterField field{FilterField::kColumn};
    if (place == 0U) {
        field = FilterField::kAnywhere;
    } else if (place == 1U) {
        field = FilterField::kMessage;
    } else {
        // A column.
    }
    return field;
}

std::size_t place_column(const std::size_t place) noexcept {
    return (place >= 2U) ? (place - 2U) : 0U;
}

/// Appends where @p field (and @p column) look, in words: "anywhere", "the message", or the column's name.
void append_place(const LogStore& store, const FilterField field, const std::size_t column, std::string& out) noexcept {
    if (field == FilterField::kMessage) {
        out.append("the message");
    } else if (field == FilterField::kColumn) {
        const std::vector<std::string>& names{store.column_names()};
        out.append((column < names.size()) ? names[column] : std::string{"a column"});
    } else {
        out.append("anywhere");
    }
}

/// "hiding "a", "b" in the message (case)" for @p words.
std::string words_part(const LogStore& store, const std::vector<FilterOut>& words) noexcept {
    std::string part{"hiding"};
    for (std::size_t i{0U}; i < words.size(); ++i) {
        const FilterOut& word{words[i]};
        part.append((i == 0U) ? " \"" : ", \"");
        part.append(word.text);
        part.append("\"");
        if (word.field != FilterField::kAnywhere) {
            part.append(" in ");
            append_place(store, word.field, word.column, part);
        }
        part.append(word.match_case ? " (case)" : "");
    }
    return part;
}

/// "levels off: TRACE, DEBUG" for the levels of @p store that @p shown turns off; empty for none.
std::string levels_part(const LogStore& store, const std::array<bool, kMaxLevels>& shown) noexcept {
    const LevelSet& levels{store.levels()};
    std::string part{};
    for (std::size_t i{0U}; i < levels.size(); ++i) {
        const Level level{levels.at(i)};
        if (!shown[level_index(level)]) {
            part.append(part.empty() ? "levels off: " : ", ");
            part.append(levels.name(level));
        }
    }
    return part;
}

}  // namespace

void LogBrowser::configure(const BrowseSettings& settings) noexcept {
    filter_ = LogFilter{};
    filter_.levels = settings.levels;
    for (const FilterOut& word : settings.out) {
        if (filter_.out.size() < kMaxFilterOuts) {
            filter_.out.push_back(word);
        }
    }
    match_filter_ = LogFilter{};
    shown_.reset();
    matched_.reset();
    search_ = settings.search;
    searched_.clear();
    searched_case_ = false;
    match_case_ = settings.match_case;
    filter_on_ = settings.filter && !search_.empty();
    has_match_ = false;
    current_match_ = 0U;
    scroll_to_match_ = false;
    new_search_ = true;
    follow_ = true;
    anchor_ = 0U;
    prompt_ = PromptKind::kNone;
    input_.clear();
    out_place_ = 0U;
    confirm_path_.clear();
    export_path_ = settings.export_path;
    exit_path_ = settings.export_path;
    exit_exported_ = false;
    exit_status_ = takt::Status::kOk;
    exit_lines_ = 0U;
    message_.clear();
    status_.clear();
}

void LogBrowser::handle_key(const Key& key, const LogStore& store, const std::int32_t utc_offset_minutes,
                            bool& quit) noexcept {
    message_.clear();
    if (key.code == KeyCode::kInterrupt) {
        quit = true;
    } else if (prompt_ != PromptKind::kNone) {
        handle_prompt_key(key, store, utc_offset_minutes);
    } else if (key.code == KeyCode::kText) {
        handle_command(key.chars(), store, quit);
    } else {
        handle_move(key.code);
    }
}

void LogBrowser::handle_command(const std::string_view text, const LogStore& store, bool& quit) noexcept {
    if ((text == "q") || (text == "Q")) {
        quit = true;
    } else if (text == "/") {
        open_prompt(PromptKind::kSearch, search_);
    } else if ((text == "n") || (text == "N")) {
        move_match(text == "N");
    } else if (text == "f") {
        toggle_filter();
    } else if (text == "c") {
        match_case_ = !match_case_;
        message_ = match_case_ ? "match case: on" : "match case: off";
    } else if (text == "x") {
        out_place_ = 0U;
        open_prompt(PromptKind::kFilterOut, std::string_view{});
    } else if (text == "X") {
        remove_word();
    } else if ((text.size() == 1U) && (text[0U] >= '0') && (text[0U] <= '9')) {
        toggle_level(text[0U], store);
    } else if (text == "e") {
        open_prompt(PromptKind::kExport, export_path_.empty() ? kDefaultExportPath : std::string_view{export_path_});
    } else if ((text == "?") || (text == "h")) {
        message_ = std::string{kHelp};
    } else {
        // No meaning.
    }
}

void LogBrowser::toggle_filter() noexcept {
    if (search_.empty()) {
        message_ = "f shows only the lines with the search: search first with /";
    } else {
        filter_on_ = !filter_on_;
        scroll_to_match_ = has_match_;  // The rows change: the current match stays in view.
    }
}

void LogBrowser::remove_word() noexcept {
    if (filter_.out.empty()) {
        message_ = "no word filters out lines (x adds one)";
    } else {
        message_ = "showing again the lines with \"" + filter_.out.back().text + "\"";
        filter_.out.pop_back();
    }
}

void LogBrowser::toggle_level(const char digit, const LogStore& store) noexcept {
    if (digit == '0') {
        filter_.levels = kAllLevelsShown;
        return;
    }
    const auto order{static_cast<std::size_t>(digit - '1')};
    const LevelSet& levels{store.levels()};
    if (order < levels.size()) {
        const std::size_t index{level_index(levels.at(order))};
        filter_.levels[index] = !filter_.levels[index];
    } else {
        message_ = "no level " + std::string(1U, digit) + ": " + std::to_string(levels.size()) + " levels are in use";
    }
}

void LogBrowser::handle_move(const KeyCode code) noexcept {
    const std::uint32_t page{(page_rows_ > 1U) ? (page_rows_ - 1U) : 1U};
    switch (code) {
        case KeyCode::kEscape:
            search_.clear();
            filter_on_ = false;
            break;
        case KeyCode::kUp:
            scroll(-1);
            break;
        case KeyCode::kDown:
            scroll(1);
            break;
        case KeyCode::kPageUp:
            scroll(-static_cast<std::int64_t>(page));
            break;
        case KeyCode::kPageDown:
            scroll(static_cast<std::int64_t>(page));
            break;
        case KeyCode::kHome:
            set_end(lowest_end(), true);
            break;
        case KeyCode::kEnd:
            follow_ = true;
            break;
        case KeyCode::kText:
        case KeyCode::kEnter:
        case KeyCode::kBackspace:
        case KeyCode::kTab:
        case KeyCode::kBackTab:
        case KeyCode::kLeft:
        case KeyCode::kRight:
        case KeyCode::kDelete:
        case KeyCode::kInterrupt:
        case KeyCode::kClearLine:
        default:
            break;  // No meaning without a prompt (text and Ctrl+C are handled before).
    }
}

void LogBrowser::handle_prompt_key(const Key& key, const LogStore& store,
                                   const std::int32_t utc_offset_minutes) noexcept {
    switch (key.code) {
        case KeyCode::kEscape:
            prompt_ = PromptKind::kNone;
            input_.clear();
            break;
        case KeyCode::kEnter:
            take_prompt(store, utc_offset_minutes);
            break;
        case KeyCode::kBackspace:
            remove_last_character(input_);
            confirm_path_.clear();
            break;
        case KeyCode::kClearLine:
            input_.clear();
            confirm_path_.clear();
            break;
        case KeyCode::kTab:
        case KeyCode::kBackTab:
            if (prompt_ == PromptKind::kFilterOut) {
                // The places in turn: anywhere, the message, then each column.
                const std::size_t count{place_count(store)};
                const std::size_t place{(out_place_ < count) ? out_place_ : 0U};
                out_place_ = (key.code == KeyCode::kTab) ? ((place + 1U) % count) : ((place + count - 1U) % count);
            }
            break;
        case KeyCode::kText: {
            const std::size_t limit{(prompt_ == PromptKind::kExport) ? kMaxExportPathBytes : kMaxFilterTextBytes};
            if ((input_.size() + key.length) <= limit) {
                input_.append(key.chars());
                confirm_path_.clear();
            }
            break;
        }
        case KeyCode::kUp:
        case KeyCode::kDown:
        case KeyCode::kLeft:
        case KeyCode::kRight:
        case KeyCode::kPageUp:
        case KeyCode::kPageDown:
        case KeyCode::kHome:
        case KeyCode::kEnd:
        case KeyCode::kDelete:
        case KeyCode::kInterrupt:
        default:
            break;  // No meaning in a prompt, which types only at its end.
    }
}

void LogBrowser::take_prompt(const LogStore& store, const std::int32_t utc_offset_minutes) noexcept {
    const PromptKind kind{prompt_};
    prompt_ = PromptKind::kNone;
    if (kind == PromptKind::kSearch) {
        search_ = input_;
        filter_on_ = filter_on_ && !search_.empty();
        new_search_ = true;
    } else if ((kind == PromptKind::kFilterOut) && !input_.empty()) {
        if (filter_.out.size() >= kMaxFilterOuts) {
            message_ = "at most " + std::to_string(kMaxFilterOuts) + " words filter out lines (X removes the last)";
        } else {
            filter_.out.push_back(FilterOut{input_, place_field(out_place_), place_column(out_place_), match_case_});
        }
    } else if ((kind == PromptKind::kExport) && !input_.empty()) {
        take_export(store, utc_offset_minutes);
        if (prompt_ == PromptKind::kExport) {
            return;  // Asking before replacing a file: the prompt and its text stay.
        }
    } else {
        // An empty word or file name: nothing to do.
    }
    input_.clear();
    confirm_path_.clear();
}

void LogBrowser::take_export(const LogStore& store, const std::int32_t utc_offset_minutes) noexcept {
    const takt::Result<bool> exists{takt::file_exists(input_.c_str())};
    if (exists.has_value() && exists.value() && (confirm_path_ != input_)) {
        confirm_path_ = input_;
        prompt_ = PromptKind::kExport;  // Stays open: Enter again replaces the file.
        message_ = input_ + " exists: Enter replaces it, Esc keeps it";
        return;
    }
    std::size_t lines{0U};
    const takt::Status status{export_shown(store, input_.c_str(), utc_offset_minutes, lines)};
    message_ = takt::is_ok(status) ? ("exported " + std::to_string(lines) + " lines to " + input_)
                                   : ("export failed (" + std::string{takt::to_string(status)} + "): " + input_);
    export_path_ = input_;
}

void LogBrowser::open_prompt(const PromptKind kind, const std::string_view text) noexcept {
    prompt_ = kind;
    input_.assign(text.substr(0U, (kind == PromptKind::kExport) ? kMaxExportPathBytes : kMaxFilterTextBytes));
    confirm_path_.clear();
}

void LogBrowser::move_match(const bool newer) noexcept {
    const std::size_t count{matched_.size()};
    if (search_.empty()) {
        message_ = "no search: / searches";
        return;
    }
    if (!has_match_ || (count == 0U)) {
        message_ = "no match";
        return;
    }
    std::size_t at{matched_.lower_bound(current_match_)};
    if (newer) {
        at = ((at + 1U) < count) ? (at + 1U) : 0U;  // After the newest: the oldest.
    } else {
        at = (at > 0U) ? (at - 1U) : (count - 1U);  // Before the oldest: the newest.
    }
    current_match_ = matched_.number(at);
    scroll_to_match_ = true;
}

std::size_t LogBrowser::lowest_end() const noexcept {
    const std::size_t size{shown_.size()};
    return (size < page_rows_) ? size : static_cast<std::size_t>(page_rows_);
}

std::size_t LogBrowser::end_position() const noexcept {
    const std::size_t size{shown_.size()};
    if (follow_ || (size == 0U)) {
        return size;
    }
    std::size_t end{shown_.lower_bound(anchor_)};
    if ((end < size) && (shown_.number(end) == anchor_)) {
        ++end;  // The anchored line is the last shown.
    }
    const std::size_t lowest{lowest_end()};
    end = (end > size) ? size : end;
    return (end < lowest) ? lowest : end;
}

void LogBrowser::set_end(const std::size_t end, const bool follow_at_bottom) noexcept {
    const std::size_t size{shown_.size()};
    if ((size == 0U) || ((end >= size) && follow_at_bottom)) {
        follow_ = true;
        return;
    }
    std::size_t clamped{(end > size) ? size : end};
    clamped = (clamped < 1U) ? 1U : clamped;
    follow_ = false;
    anchor_ = shown_.number(clamped - 1U);
}

void LogBrowser::scroll(const std::int64_t rows) noexcept {
    const std::size_t size{shown_.size()};
    const std::size_t end{end_position()};
    std::size_t target{0U};
    if (rows < 0) {
        const auto back{static_cast<std::size_t>(-rows)};
        target = (end > back) ? (end - back) : 0U;
    } else {
        const auto forward{static_cast<std::size_t>(rows)};
        target = ((size - end) > forward) ? (end + forward) : size;
    }
    const std::size_t lowest{lowest_end()};
    set_end((target < lowest) ? lowest : target, true);
}

void LogBrowser::update(const LogStore& store) noexcept {
    filter_.match_case = match_case_;
    filter_.text.assign(filter_on_ ? search_ : std::string{});
    shown_.update(store, filter_);
    match_filter_ = filter_;
    match_filter_.text.assign(search_);
    const std::string_view text{used_text(match_filter_)};
    const bool changed{new_search_ || (text != std::string_view{searched_}) || (match_case_ != searched_case_)};
    new_search_ = false;
    searched_.assign(text);
    searched_case_ = match_case_;
    if (text.empty()) {
        has_match_ = false;
        matched_.reset();
        scroll_to_match_ = false;
        return;
    }
    matched_.update(store, match_filter_);
    const std::size_t count{matched_.size()};
    if (changed) {
        // A new search starts at the newest match, and shows it.
        has_match_ = count > 0U;
        if (has_match_) {
            current_match_ = matched_.number(count - 1U);
            scroll_to_match_ = true;
        }
    } else if (count == 0U) {
        has_match_ = false;
    } else if (!has_match_) {
        current_match_ = matched_.number(count - 1U);  // The first match has come: it is current, not shown.
        has_match_ = true;
    } else {
        // The current match stays; when it has left (the history, a level hidden), the next one is.
        const std::size_t at{matched_.lower_bound(current_match_)};
        current_match_ = matched_.number((at < count) ? at : (count - 1U));
    }
    if (scroll_to_match_ && has_match_) {
        const std::size_t row{shown_.lower_bound(current_match_)};
        if ((row < shown_.size()) && (shown_.number(row) == current_match_)) {
            // The match in the middle of the lines' rows, and held there while lines arrive.
            set_end(row + 1U + (static_cast<std::size_t>(page_rows_) / 2U), false);
        }
    }
    scroll_to_match_ = false;
}

bool LogBrowser::wants_status(const LogStore& store) const noexcept {
    bool hidden{false};
    const LevelSet& levels{store.levels()};
    for (std::size_t i{0U}; i < levels.size(); ++i) {
        hidden = hidden || !filter_.levels[level_index(levels.at(i))];
    }
    return (prompt_ != PromptKind::kNone) || !message_.empty() || !search_.empty() || !filter_.out.empty() || hidden ||
           !follow_;
}

std::string LogBrowser::prompt_status(const LogStore& store) const noexcept {
    std::string text{};
    switch (prompt_) {
        case PromptKind::kSearch:
            text = match_case_ ? "search (match case): " : "search: ";
            break;
        case PromptKind::kFilterOut:
            text = "filter out, in ";
            append_place(store, place_field(out_place_), place_column(out_place_), text);
            text.append(match_case_ ? ", match case" : "");
            text.append(" (Tab: where): ");
            break;
        case PromptKind::kExport:
            text = "export " + std::to_string(shown_.size()) + " lines to (.csv: CSV): ";
            break;
        case PromptKind::kNone:
        default:
            return text;
    }
    text.append(input_);
    text.append(kCursor);
    return text;
}

void LogBrowser::append_state(const LogStore& store, std::string& text) const noexcept {
    if (!search_.empty()) {
        std::string part{"search \"" + search_ + "\": "};
        part.append(has_match_ ? (std::to_string(matched_.lower_bound(current_match_) + 1U) + "/" +
                                  std::to_string(matched_.size()))
                               : std::string{"no match"});
        part.append(filter_on_ ? ", filtered" : "");
        part.append(match_case_ ? ", match case" : "");
        append_part(text, part);
    }
    if (!filter_.out.empty()) {
        append_part(text, words_part(store, filter_.out));
    }
    const std::string off{levels_part(store, filter_.levels)};
    if (!off.empty()) {
        append_part(text, off);
    }
    if (!follow_) {
        append_part(
            text, "line " + std::to_string(end_position()) + " of " + std::to_string(shown_.size()) + " (End follows)");
    }
    if (message_.empty()) {
        append_part(text, "? keys");
    }
}

void LogBrowser::make_status(const LogStore& store) noexcept {
    std::string text{prompt_status(store)};
    if (!message_.empty()) {
        append_part(text, message_);
    }
    if (prompt_ == PromptKind::kNone) {
        append_state(store, text);
    }
    status_.clear();
    sanitize(text, status_);
}

void LogBrowser::compose(const LogStore& store, const std::uint32_t log_rows, ComposeOptions& options) noexcept {
    const bool shown{wants_status(store) && (log_rows > 0U)};
    const std::uint32_t rows{shown ? (log_rows - 1U) : log_rows};
    page_rows_ = (rows > 0U) ? rows : 1U;
    if (shown) {
        make_status(store);
    } else {
        status_.clear();
    }
    options.lines = &shown_;
    options.lines_end = end_position();
    options.mark = searched_;
    options.mark_case = match_case_;
    options.has_current = has_match_;
    options.current = current_match_;
    options.status = status_;
}

takt::Status LogBrowser::export_shown(const LogStore& store, const char* const path,
                                      const std::int32_t utc_offset_minutes, std::size_t& lines) const noexcept {
    lines = shown_.size();
    return export_to_file(path, autosave_format(std::string_view{(path == nullptr) ? "" : path}), store, shown_,
                          utc_offset_minutes);
}

takt::Status LogBrowser::export_at_exit(const LogStore& store, const std::int32_t utc_offset_minutes) noexcept {
    if (exit_path_.empty()) {
        return takt::Status::kOk;
    }
    update(store);
    exit_exported_ = true;
    exit_status_ = export_shown(store, exit_path_.c_str(), utc_offset_minutes, exit_lines_);
    return exit_status_;
}

}  // namespace logw
