#include "logw/log/store.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "logw/text/sanitize.hpp"
#include "logw/text/width.hpp"
#include "takt/numeric/integer.hpp"

namespace logw {
namespace {

constexpr std::uint64_t kOne{1U};

}  // namespace

takt::Status LogStore::init(const StoreConfig& config) noexcept {
    const bool history_ok{(config.history_lines > 0U) && (config.history_lines <= kMaxHistoryLines)};
    const bool message_ok{(config.max_message_bytes >= kMinMessageBytes) &&
                          (config.max_message_bytes <= kMaxMessageBytes)};
    if (!history_ok || !message_ok) {
        return takt::Status::kInvalidArgument;
    }
    config_ = config;
    ready_ = true;
    ring_.clear();
    head_ = 0U;
    summaries_ = {};
    column_widths_ = {};
    total_ = 0U;
    dropped_ = 0U;
    ++version_;
    ++generation_;
    return takt::Status::kOk;
}

void LogStore::add(const Level level, const std::int64_t unix_ms, const std::string_view message,
                   const ColumnViews& columns, const std::uint32_t source) noexcept {
    Level routed{level};
    if (!ready_ || !levels_.route(level, routed)) {
        return;
    }
    std::string text{};
    sanitize(message, text, config_.max_message_bytes);  // Stops at max_message_bytes: no larger copy.

    LevelSummary& entry{summaries_[level_index(level_from_index(level_index(routed)))]};
    entry.count = takt::saturating_add(entry.count, kOne);
    entry.has_latest = true;
    entry.latest_unix_ms = unix_ms;
    entry.latest_text = text;

    ColumnValues values{};
    std::size_t count{0U};
    for (std::size_t i{0U}; i < kMaxColumns; ++i) {
        if (!columns[i].empty()) {
            count = i + 1U;
        }
    }
    std::string value{};
    for (std::size_t i{0U}; i < count; ++i) {
        value.clear();  // sanitize() appends.
        sanitize(columns[i], value, kMaxColumnValueBytes);
        values.text.append(value);
        values.ends[i] = static_cast<std::uint16_t>(values.text.size());  // At most kMaxColumns x 256 bytes.
        const std::size_t width{display_width(value)};
        const std::size_t shown{(width < kMaxColumnCells) ? width : kMaxColumnCells};
        column_widths_[i] = std::max(column_widths_[i], shown);
    }
    values.count = static_cast<std::uint8_t>(count);

    StoredLine stored{routed, unix_ms, std::move(text), std::move(values), source};
    if (ring_.size() < config_.history_lines) {
        ring_.push_back(std::move(stored));
    } else {
        ring_[head_] = std::move(stored);
        head_ = (head_ + 1U) % config_.history_lines;
    }
    total_ = takt::saturating_add(total_, kOne);
    ++version_;
}

void LogStore::set_dropped(const std::uint64_t dropped) noexcept {
    if (dropped_ != dropped) {
        dropped_ = dropped;
        ++version_;
    }
}

void LogStore::clear() noexcept {
    ring_.clear();
    head_ = 0U;
    summaries_ = {};
    column_widths_ = {};
    total_ = 0U;
    ++version_;
    ++generation_;
}

const LevelSummary& LogStore::summary(const Level level) const noexcept {
    return summaries_[level_index(level_from_index(level_index(level)))];
}

void LogStore::set_levels(const LevelSet& levels) noexcept {
    levels_ = levels;
    std::vector<StoredLine> kept{};
    kept.reserve(ring_.size());
    for (std::size_t i{0U}; i < ring_.size(); ++i) {
        StoredLine& stored{ring_[(head_ + i) % ring_.size()]};
        Level level{stored.level};
        if (levels_.route(stored.level, level)) {
            stored.level = level;
            kept.push_back(std::move(stored));
        }
    }
    ring_ = std::move(kept);
    head_ = 0U;
    for (std::size_t id{0U}; id < kMaxLevels; ++id) {
        if (!levels_.contains(level_from_index(id))) {
            summaries_[id] = LevelSummary{};
        }
    }
    total_ = ring_.size();
    ++version_;
    ++generation_;
}

void LogStore::set_columns(const std::vector<std::string>& names) noexcept {
    column_names_.clear();
    std::string name{};
    for (std::size_t i{0U}; (i < names.size()) && (i < kMaxColumns); ++i) {
        name.clear();  // sanitize() appends.
        sanitize(names[i], name, kMaxColumnNameBytes);
        column_names_.push_back(name);
    }
    column_widths_ = {};
    ++version_;
}

const std::vector<std::string>& LogStore::column_names() const noexcept {
    return column_names_;
}

std::size_t LogStore::column_width(const std::size_t index) const noexcept {
    return (index < kMaxColumns) ? column_widths_[index] : 0U;
}

const LevelSet& LogStore::levels() const noexcept {
    return levels_;
}

std::size_t LogStore::size() const noexcept {
    return ring_.size();
}

const StoredLine& LogStore::line(const std::size_t index) const noexcept {
    return ring_[(head_ + index) % ring_.size()];
}

std::uint64_t LogStore::total() const noexcept {
    return total_;
}

std::uint64_t LogStore::dropped() const noexcept {
    return dropped_;
}

std::uint64_t LogStore::version() const noexcept {
    return version_;
}

std::uint64_t LogStore::generation() const noexcept {
    return generation_;
}

const StoreConfig& LogStore::config() const noexcept {
    return config_;
}

std::size_t copy_new_lines(const LogStore& from, const std::uint64_t total_before,
                           const std::uint64_t generation_before, LogStore& to, const std::uint32_t source) noexcept {
    if ((from.generation() != generation_before) || (total_before > from.total())) {
        return 0U;
    }
    const std::uint64_t added{from.total() - total_before};
    const std::size_t count{(added < from.size()) ? static_cast<std::size_t>(added) : from.size()};
    // Bounded: at most from.size() lines.
    for (std::size_t i{from.size() - count}; i < from.size(); ++i) {
        const StoredLine& line{from.line(i)};
        ColumnViews columns{};
        for (std::size_t c{0U}; c < kMaxColumns; ++c) {
            columns[c] = line.columns.at(c);
        }
        to.add(line.level, line.unix_ms, line.text, columns, source);
    }
    return count;
}

}  // namespace logw
