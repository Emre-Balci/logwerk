#include "logw/log/autosave.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "takt/containers/span.hpp"
#include "takt/file/file.hpp"

namespace logw {
namespace {

constexpr std::size_t kMainTarget{0U};
constexpr std::size_t kMinNumberDigits{4U};

[[nodiscard]] bool is_separator(const char character) noexcept {
    return (character == '/') || (character == '\\');
}

[[nodiscard]] bool is_file_name_character(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) || ((character >= 'a') && (character <= 'z')) ||
           ((character >= '0') && (character <= '9')) || (character == '_') || (character == '-');
}

/// The position of the extension's '.' in @p path, or path.size() when it has none.
[[nodiscard]] std::size_t extension_position(const std::string_view path) noexcept {
    std::size_t name_start{0U};
    for (std::size_t i{0U}; i < path.size(); ++i) {
        if (is_separator(path[i])) {
            name_start = i + 1U;
        }
    }
    std::size_t dot{path.size()};
    for (std::size_t i{name_start + 1U}; i < path.size(); ++i) {  // A leading '.' is part of the name.
        if (path[i] == '.') {
            dot = i;
        }
    }
    return dot;
}

[[nodiscard]] char lower_ascii(const char character) noexcept {
    return ((character >= 'A') && (character <= 'Z')) ? static_cast<char>(character - 'A' + 'a') : character;
}

[[nodiscard]] takt::Span<const std::uint8_t> bytes_of(const std::string_view text) noexcept {
    // Deviation (MISRA C++:2023 Rule 8.2.5): the text is written as its bytes.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): unsigned char may alias any object
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

/// Sets @p same to whether the file @p file of @p size bytes starts with @p header (always true for an empty
/// header). Reads header.size() bytes at most.
/// @return kOk; the file's read error.
[[nodiscard]] takt::Status starts_with(takt::File& file, const std::uint64_t size, const std::string& header,
                                       bool& same) noexcept {
    same = true;
    if (header.empty()) {
        return takt::Status::kOk;
    }
    if (size < header.size()) {
        same = false;
        return takt::Status::kOk;
    }
    std::string start(header.size(), '\0');
    // Deviation (MISRA C++:2023 Rule 8.2.5): the bytes are read into the string's storage.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast): unsigned char may alias any object
    const takt::Span<std::uint8_t> buffer{reinterpret_cast<std::uint8_t*>(start.data()), start.size()};
    const takt::Status status{file.read_exact_at(buffer, 0U)};
    if (status == takt::Status::kOutOfRange) {
        same = false;  // Shorter than its size said: not this header.
        return takt::Status::kOk;
    }
    same = takt::is_ok(status) && (start == header);
    return status;
}

}  // namespace

std::string autosave_file_path(const std::string_view path, const std::string_view level_name,
                               const std::uint32_t number) noexcept {
    const std::size_t dot{extension_position(path)};
    std::string result{path.substr(0U, dot)};
    if (!level_name.empty()) {
        result.push_back('.');
        for (const char character : level_name) {
            result.push_back(is_file_name_character(character) ? character : '_');
        }
    }
    if (number > 0U) {
        const std::string digits{std::to_string(number)};
        result.push_back('-');
        if (digits.size() < kMinNumberDigits) {
            result.append(kMinNumberDigits - digits.size(), '0');
        }
        result.append(digits);
    }
    result.append(path.substr(dot));
    return result;
}

ExportFormat autosave_format(const std::string_view path) noexcept {
    const std::string_view extension{path.substr(extension_position(path))};
    constexpr std::string_view kCsvExtension{".csv"};
    bool csv{extension.size() == kCsvExtension.size()};
    for (std::size_t i{0U}; csv && (i < extension.size()); ++i) {
        csv = lower_ascii(extension[i]) == kCsvExtension[i];
    }
    return csv ? ExportFormat::kCsv : ExportFormat::kText;
}

takt::Status AutoSave::start(const AutoSaveConfig& config) noexcept {
    // What an earlier run could not write is over: this one starts without its error.
    static_cast<void>(stop());
    error_ = takt::Status::kOk;
    error_file_.clear();
    if (config.path.size() > kMaxAutoSavePathBytes) {
        return takt::Status::kResourceLimit;
    }
    static_assert(kMaxLevels < 32U, "level_files has a bit per level id");
    constexpr std::uint32_t kKnownLevels{(1U << kMaxLevels) - 1U};
    if (config.path.empty() || (config.every < 1U) || (config.every > kMaxAutoSaveEvery) || (config.max_number < 1U) ||
        (config.max_number > kMaxAutoSaveFileNumber) ||
        (!config.all_lines && ((config.level_files & kKnownLevels) == 0U))) {
        return takt::Status::kInvalidArgument;
    }
    config_ = config;
    config_.level_files &= kKnownLevels;
    format_ = autosave_format(config_.path);
    for (Target& target : targets_) {
        target = Target{};
    }
    saved_lines_ = 0U;
    last_file_.clear();
    active_ = true;
    return takt::Status::kOk;
}

takt::Status AutoSave::add(const StoredLine& line, const std::int32_t utc_offset_minutes, const LevelSet& levels,
                           const ExportColumns& columns) noexcept {
    if (!active_) {
        return takt::Status::kOk;
    }
    if (columns.names != columns_.names) {
        if (format_ == ExportFormat::kCsv) {
            // The lines gathered go under the header of their columns; the next ones under the new header, in
            // another file (write() moves to a new numbered file when a file's header differs).
            const takt::Status flushed{flush()};
            if (!takt::is_ok(flushed)) {
                return flushed;
            }
        }
        columns_ = columns;
    }
    const std::size_t level_id{level_index(line.level)};
    std::array<std::size_t, 2U> chosen{};
    std::size_t count{0U};
    if (config_.all_lines) {
        chosen[count] = kMainTarget;
        ++count;
    }
    if ((level_id < kMaxLevels) && ((config_.level_files & (1U << level_id)) != 0U)) {
        chosen[count] = 1U + level_id;
        ++count;
        Target& target{targets_[1U + level_id]};
        if (target.level_name.empty()) {
            target.level_name = std::string{levels.name(line.level)};
        }
    }
    for (std::size_t i{0U}; i < count; ++i) {
        const std::size_t index{chosen[i]};
        Target& target{targets_[index]};
        append_export_line(format_, line, utc_offset_minutes, target.pending, levels, columns);
        ++target.pending_lines;
        ++target.in_batch;
        takt::Status status{takt::Status::kOk};
        if (target.in_batch >= config_.every) {
            target.in_batch = 0U;
            if (config_.mode == AutoSaveMode::kNewFile) {
                status = write(index, target.pending.size(), target.pending_lines);
                target.file_started = false;  // The next line starts the next numbered file.
            } else {
                target.ready_bytes = target.pending.size();
                target.ready_lines = target.pending_lines;
            }
        } else if (target.pending.size() > kAutoSavePendingBytes) {
            status = write(index, target.pending.size(), target.pending_lines);
        } else {
            // The batch is not complete yet.
        }
        if (!takt::is_ok(status)) {
            return status;
        }
    }
    return takt::Status::kOk;
}

takt::Status AutoSave::commit() noexcept {
    for (std::size_t index{0U}; active_ && (index < targets_.size()); ++index) {
        const Target& target{targets_[index]};
        if (target.ready_bytes > 0U) {
            const takt::Status status{write(index, target.ready_bytes, target.ready_lines)};
            if (!takt::is_ok(status)) {
                return status;
            }
        }
    }
    return takt::Status::kOk;
}

takt::Status AutoSave::add_new_lines(const LogStore& store, const std::uint64_t total_before,
                                     const std::uint64_t generation_before,
                                     const std::int32_t utc_offset_minutes) noexcept {
    if (!active_) {
        return takt::Status::kOk;
    }
    std::uint64_t added{0U};
    if ((store.generation() == generation_before) && (store.total() > total_before)) {
        added = store.total() - total_before;
    }
    const std::size_t held{store.size()};
    const std::size_t count{static_cast<std::size_t>(std::min<std::uint64_t>(added, held))};
    takt::Status status{takt::Status::kOk};
    if (count > 0U) {
        const ExportColumns columns{export_columns(store)};
        for (std::size_t i{held - count}; takt::is_ok(status) && (i < held); ++i) {
            status = add(store.line(i), utc_offset_minutes, store.levels(), columns);
        }
    }
    if (takt::is_ok(status)) {
        status = commit();
    }
    return status;
}

takt::Status AutoSave::stop() noexcept {
    takt::Status first{takt::Status::kOk};
    for (std::size_t index{0U}; active_ && (index < targets_.size()); ++index) {
        const Target& target{targets_[index]};
        if (!target.pending.empty()) {
            first = write(index, target.pending.size(), target.pending_lines);
        }
    }
    active_ = false;
    for (Target& target : targets_) {
        target.pending.clear();
        target.pending.shrink_to_fit();
    }
    return first;
}

takt::Status AutoSave::write(const std::size_t index, const std::size_t bytes, const std::uint32_t lines) noexcept {
    Target& target{targets_[index]};
    const bool numbered{config_.mode == AutoSaveMode::kNewFile};
    if (numbered && !target.file_started && !next_free_number(target)) {
        return fail(takt::Status::kResourceLimit,
                    autosave_file_path(config_.path, target.level_name, config_.max_number));
    }
    std::string header{};
    begin_export(format_, header, columns_);
    std::string path{};
    takt::File file{};
    takt::FileOptions options{};
    options.access = takt::FileAccess::kReadWrite;  // Read too: a CSV file's header is compared.
    options.creation = takt::FileCreation::kCreateOrOpen;
    options.append = true;
    takt::Status status{takt::Status::kOk};
    // At most two files: the current one and, when its header is not this one, the next free numbered one (which
    // does not exist, so it is created with the header; should another program create it first, that is an error).
    for (std::size_t attempt{0U}; attempt < 2U; ++attempt) {
        // kAppend writes the main path (number 0) until a header differs; kNewFile always has a number here.
        path = autosave_file_path(config_.path, target.level_name, target.number);
        status = file.open(path.c_str(), options);
        if (!takt::is_ok(status)) {
            break;
        }
        const takt::Result<std::uint64_t> size{file.size()};
        if (!size.has_value()) {
            status = size.status();
            break;
        }
        if (size.value() == 0U) {
            if (!header.empty()) {
                status = file.write_all(bytes_of(header));
            }
            break;
        }
        bool same_header{true};
        status = starts_with(file, size.value(), header, same_header);
        if (!takt::is_ok(status) || same_header) {
            break;  // Appended after what the file holds (a text file has no header: always the same).
        }
        // Nothing was written to this file, so closing it can lose nothing.
        static_cast<void>(file.close());
        status = takt::Status::kAlreadyExists;
        if (!next_free_number(target)) {
            path = autosave_file_path(config_.path, target.level_name, config_.max_number);
            status = takt::Status::kResourceLimit;
            break;
        }
    }
    if (takt::is_ok(status)) {
        status = file.write_all(bytes_of(std::string_view{target.pending}.substr(0U, bytes)));
    }
    const takt::Status closed{file.close()};
    if (takt::is_ok(status)) {
        status = closed;
    }
    if (!takt::is_ok(status)) {
        return fail(status, path);
    }
    target.pending.erase(0U, bytes);
    target.pending_lines -= lines;
    target.ready_bytes = 0U;
    target.ready_lines = 0U;
    target.file_started = numbered;
    if ((index == kMainTarget) || !config_.all_lines) {
        saved_lines_ += lines;
    }
    last_file_ = path;
    return takt::Status::kOk;
}

bool AutoSave::next_free_number(Target& target) const noexcept {
    // The next number no file has yet (files left by an earlier run are kept). Bounded by config_.max_number.
    for (std::uint32_t number{target.number + 1U}; number <= config_.max_number; ++number) {
        const std::string candidate{autosave_file_path(config_.path, target.level_name, number)};
        const takt::Result<bool> exists{takt::file_exists(candidate.c_str())};
        if (!exists.has_value() || !exists.value()) {
            target.number = number;
            return true;
        }
    }
    return false;
}

takt::Status AutoSave::flush() noexcept {
    for (std::size_t index{0U}; active_ && (index < targets_.size()); ++index) {
        const Target& target{targets_[index]};
        if (!target.pending.empty()) {
            const takt::Status status{write(index, target.pending.size(), target.pending_lines)};
            if (!takt::is_ok(status)) {
                return status;
            }
        }
    }
    return takt::Status::kOk;
}

takt::Status AutoSave::fail(const takt::Status status, const std::string& path) noexcept {
    error_ = status;
    error_file_ = path;
    active_ = false;
    for (Target& target : targets_) {
        target.pending.clear();
        target.pending.shrink_to_fit();
    }
    return status;
}

bool AutoSave::active() const noexcept {
    return active_;
}

const AutoSaveConfig& AutoSave::config() const noexcept {
    return config_;
}

std::uint64_t AutoSave::saved_lines() const noexcept {
    return saved_lines_;
}

const std::string& AutoSave::last_file() const noexcept {
    return last_file_;
}

takt::Status AutoSave::error() const noexcept {
    return error_;
}

const std::string& AutoSave::error_file() const noexcept {
    return error_file_;
}

}  // namespace logw
