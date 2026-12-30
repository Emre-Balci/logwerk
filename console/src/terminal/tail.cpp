#include "logw/terminal/tail.hpp"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <thread>

#include "logw/log/wall_clock.hpp"
#include "logw/text/width.hpp"
#include "takt/containers/span.hpp"

namespace logw {
namespace {

/// The line as LineSplitter keeps it: cut to max_line_bytes without splitting a UTF-8 sequence.
void pass_line(const std::string& line, const std::size_t max_line_bytes, const LineHandler handler,
               void* const context) noexcept {
    const std::size_t size{utf8_prefix_bytes(std::string_view{line}, max_line_bytes)};
    handler(std::string_view{line}.substr(0U, size), context);
}

bool is_utf8_continuation(const char byte) noexcept {
    return (static_cast<std::uint8_t>(byte) & 0xC0U) == 0x80U;
}

/// Drops an incomplete UTF-8 sequence at the end of a line the splitter had to cut: the codepoint started
/// before the limit but would have ended after it, so utf8_prefix_bytes() on the whole line excludes it.
void trim_incomplete_utf8_tail(std::string& line) noexcept {
    std::size_t lead{line.size()};
    std::size_t continuations{0U};
    while ((lead > 0U) && (continuations < 3U) && is_utf8_continuation(line[lead - 1U])) {
        --lead;
        ++continuations;
    }
    if (lead == 0U) {
        return;
    }
    --lead;
    const std::uint8_t first{static_cast<std::uint8_t>(line[lead])};
    std::size_t expected{0U};
    if ((first >= 0xC2U) && (first <= 0xDFU)) {
        expected = 2U;
    } else if ((first >= 0xE0U) && (first <= 0xEFU)) {
        expected = 3U;
    } else if ((first >= 0xF0U) && (first <= 0xF4U)) {
        expected = 4U;
    } else {
        return;
    }
    if ((line.size() - lead) < expected) {
        line.resize(lead);
    }
}

/// What read_stream()'s handler needs to push one line into the inbox.
struct PushContext final {
    const LineFormat* format{nullptr};
    LineInbox* inbox{nullptr};
};

void push_line(const std::string_view line, void* const context) noexcept {
    const auto* const push_context{static_cast<const PushContext*>(context)};
    const ReadLine read{read_line(*push_context->format, line)};
    static_cast<void>(push_context->inbox->push(read.level, unix_now_ms(), read.message, read.columns));
}

/// Sleeps @p interval in steps of at most 50 ms, checking @p stop between them.
/// @return false if stop became true, true when the whole interval passed without it.
bool sleep_poll_interval(const std::chrono::milliseconds interval, const std::atomic<bool>& stop) noexcept {
    constexpr std::chrono::milliseconds kMaxStep{50};
    std::chrono::milliseconds remaining{interval};
    while (remaining > std::chrono::milliseconds::zero()) {
        if (stop.load(std::memory_order_relaxed)) {
            return false;
        }
        const std::chrono::milliseconds step{(remaining < kMaxStep) ? remaining : kMaxStep};
        std::this_thread::sleep_for(step);
        remaining -= step;
    }
    return !stop.load(std::memory_order_relaxed);
}

}  // namespace

LineSplitter::LineSplitter(const std::size_t max_line_bytes) noexcept
    : max_line_bytes_{
          (max_line_bytes < 1U) ? 1U : ((max_line_bytes > kMaxTailLineBytes) ? kMaxTailLineBytes : max_line_bytes)} {
    line_.reserve(max_line_bytes_ + 1U);
}

void LineSplitter::feed(const std::string_view bytes, const LineHandler handler, void* const context) noexcept {
    for (const char byte : bytes) {
        if (byte == '\n') {
            std::size_t line_bytes{length_};
            if (line_.size() > max_line_bytes_) {
                line_.pop_back();  // The pending '\r' directly before the '\n'.
                --line_bytes;
            } else if (!line_.empty() && (line_.back() == '\r') && (length_ == line_.size())) {
                // Only a '\r' that is the last byte seen stands directly before the '\n'.
                line_.pop_back();
                --line_bytes;
            }
            if (line_bytes > max_line_bytes_) {
                trim_incomplete_utf8_tail(line_);
            }
            pass_line(line_, max_line_bytes_, handler, context);
            reset();
        } else {
            if (line_.size() > max_line_bytes_) {
                line_.pop_back();  // The '\r' was not directly before a '\n', and is past the limit.
            }
            if (line_.size() < max_line_bytes_) {
                line_.push_back(byte);
            } else if (byte == '\r') {
                line_.push_back(byte);  // Kept until the next byte says whether it is before a '\n'.
            }
            ++length_;
        }
    }
}

void LineSplitter::finish(const LineHandler handler, void* const context) noexcept {
    if (length_ > 0U) {
        if (length_ > max_line_bytes_) {
            trim_incomplete_utf8_tail(line_);
        }
        pass_line(line_, max_line_bytes_, handler, context);
    }
    reset();
}

void LineSplitter::reset() noexcept {
    line_.clear();
    length_ = 0U;
}

takt::Status read_stream(takt::File& file, LineSplitter& splitter, const LineFormat& format, LineInbox& inbox,
                         const TailOptions& options, const std::atomic<bool>& stop) noexcept {
    std::array<std::uint8_t, kTailReadChunk> buffer{};
    PushContext context{&format, &inbox};
    std::size_t bytes_read{0U};
    // Not bounded by a count: without follow it ends at the end of the input; with follow it runs until stop,
    // one read or one poll interval per round.
    for (;;) {
        if (stop.load(std::memory_order_relaxed)) {
            return takt::Status::kOk;
        }
        const takt::Result<std::size_t> read_result{file.read(takt::Span<std::uint8_t>{buffer.data(), buffer.size()})};
        if (!read_result.has_value()) {
            return read_result.status();
        }
        const std::size_t count{read_result.value()};
        if (count > 0U) {
            bytes_read += count;
            splitter.feed(std::string_view{reinterpret_cast<const char*>(buffer.data()), count}, push_line, &context);
            continue;
        }
        if (!options.follow) {
            splitter.finish(push_line, &context);
            return takt::Status::kOk;
        }
        if (!sleep_poll_interval(options.poll_interval, stop)) {
            return takt::Status::kOk;
        }
        const takt::Result<std::uint64_t> size{file.size()};
        if (!size.has_value()) {
            return size.status();
        }
        if (size.value() < bytes_read) {
            splitter.reset();
            const takt::Result<std::uint64_t> position{file.seek(0, takt::SeekOrigin::kBegin)};
            if (!position.has_value()) {
                return position.status();
            }
            bytes_read = 0U;
        }
    }
}

}  // namespace logw
