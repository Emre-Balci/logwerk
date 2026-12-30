#include "logw/log/inbox.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>

#include "logw/text/width.hpp"
#include "takt/core/assert.hpp"

namespace logw {

takt::Status LineInbox::init(const std::size_t capacity, const std::size_t max_line_bytes) noexcept {
    const bool capacity_ok{(capacity > 0U) && (capacity <= kMaxInboxLines)};
    const bool line_bytes_ok{(max_line_bytes > 0U) && (max_line_bytes <= kMaxInboxLineBytes)};
    const std::scoped_lock lock{mutex_};
    head_ = 0U;
    count_ = 0U;
    // Divided rather than multiplied: 65536 × 65536 does not fit a 32-bit std::size_t.
    const bool total_ok{capacity_ok && line_bytes_ok && (max_line_bytes <= (kMaxInboxTotalBytes / capacity))};
    if (!total_ok) {
        // Unusable until a successful init(): push() drops everything.
        slots_.clear();
        drain_buffer_.clear();
        max_line_bytes_ = 0U;
        return (capacity_ok && line_bytes_ok) ? takt::Status::kResourceLimit : takt::Status::kInvalidArgument;
    }
    slots_.resize(capacity);
    for (Slot& slot : slots_) {
        slot.text.clear();
        slot.text.reserve(max_line_bytes);
    }
    drain_buffer_.clear();
    drain_buffer_.reserve(max_line_bytes);
    max_line_bytes_ = max_line_bytes;
    return takt::Status::kOk;
}

bool LineInbox::push(const Level level, const std::int64_t unix_ms, const std::string_view text,
                     const ColumnViews& columns) noexcept {
    const std::scoped_lock lock{mutex_};
    if ((slots_.empty()) || (count_ >= slots_.size())) {
        ++dropped_;
        return false;
    }
    Slot& slot{slots_[(head_ + count_) % slots_.size()]};
    slot.level = level;
    slot.unix_ms = unix_ms;
    slot.text.clear();  // Keeps its capacity: max_line_bytes, reserved at init().
    for (std::size_t i{0U}; i < kMaxColumns; ++i) {
        const std::string_view value{columns[i]};
        const std::size_t length{utf8_prefix_bytes(value, max_line_bytes_ - slot.text.size())};
        if (length > 0U) {
            slot.text.append(value.substr(0U, length));
        }
        slot.column_ends[i] = slot.text.size();
    }
    const std::size_t length{utf8_prefix_bytes(text, max_line_bytes_ - slot.text.size())};
    if (length > 0U) {
        slot.text.append(text.substr(0U, length));
    }
    ++count_;
    return true;
}

std::size_t LineInbox::drain(const InboxSink sink, void* const context, const std::size_t max_lines) noexcept {
    TAKT_ASSERT(sink != nullptr);
    std::size_t drained{0U};
    // The guard keeps the lines queued when assertions are disabled.
    while ((sink != nullptr) && (drained < max_lines)) {
        Level level{Level::kInfo};
        std::int64_t unix_ms{0};
        std::array<std::size_t, kMaxColumns> column_ends{};
        {
            const std::scoped_lock lock{mutex_};
            if (count_ == 0U) {
                break;
            }
            Slot& slot{slots_[head_]};
            drain_buffer_.swap(slot.text);
            level = slot.level;
            unix_ms = slot.unix_ms;
            column_ends = slot.column_ends;
            head_ = (head_ + 1U) % slots_.size();
            --count_;
        }
        // The lock is released before the sink runs; drain_buffer_ belongs to this draining thread.
        const std::string_view all{drain_buffer_.data(), drain_buffer_.size()};
        ColumnViews columns{};
        std::size_t begin{0U};
        for (std::size_t i{0U}; i < kMaxColumns; ++i) {
            const std::size_t end{(column_ends[i] < all.size()) ? column_ends[i] : all.size()};
            const std::size_t from{(begin < end) ? begin : end};
            columns[i] = all.substr(from, end - from);
            begin = end;
        }
        const InboxLine line{level, unix_ms, all.substr(begin), columns};
        sink(line, context);
        ++drained;
    }
    return drained;
}

std::uint64_t LineInbox::dropped() const noexcept {
    const std::scoped_lock lock{mutex_};
    return dropped_;
}

std::size_t LineInbox::size() const noexcept {
    const std::scoped_lock lock{mutex_};
    return count_;
}

}  // namespace logw
