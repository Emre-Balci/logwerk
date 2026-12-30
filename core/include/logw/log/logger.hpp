/// @file logger.hpp
/// @brief Logging from any thread, real-time ones included: logwerk queues a compact record without blocking,
///        allocating or formatting, and the view's thread drains it.
///
/// This is taktwerk's design (external/taktwerk/include/takt/diagnostics/logger.hpp) with logwerk's levels (level.hpp)
/// and any number of producer threads: records go through taktwerk's lock-free MpmcQueue instead of one SpscQueue per
/// thread. The arguments are taktwerk's LogArgument (copied, at most takt::kMaxLogArguments), and the message is
/// formatted by taktwerk's rules ("{}" placeholders; see takt::format_log_record()).
///
/// @code
///   logw::Logger<4096U> g_log{};                       // static storage: it embeds its queue
///   g_log.warn("cycle {} overran by {} ns", cycle, ns);  // any thread; the format must be a string literal
///   // The view's thread (not real-time):
///   g_log.drain(&on_entry, &context, 256U);
/// @endcode

#ifndef LOGW_LOG_LOGGER_HPP
#define LOGW_LOG_LOGGER_HPP

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "logw/level/level.hpp"
#include "takt/concurrency/mpmc_queue.hpp"
#include "takt/containers/span.hpp"
#include "takt/core/assert.hpp"
#include "takt/core/config.hpp"
#include "takt/diagnostics/logger.hpp"
#include "takt/time/clock.hpp"

namespace logw {

// A producer may be a real-time thread: none of the logger's atomics may hide a lock.
static_assert(std::atomic<std::uint64_t>::is_always_lock_free, "logw::Logger needs lock-free atomics");
static_assert(std::atomic<std::uint32_t>::is_always_lock_free, "logw::Logger needs lock-free atomics");
static_assert(std::atomic<Level>::is_always_lock_free, "logw::Logger needs lock-free atomics");

/// One log call on its way from a producer to the draining thread: taktwerk's record (time, format, arguments)
/// and logwerk's level. Trivially copyable. base.level is not used (it stays kDebug).
///
/// @warning As in taktwerk, base.format is not copied: it must have static storage duration (a string literal).
struct Record final {
    takt::LogRecord base{};
    Level level{Level::kInfo};
};

/// Longest message format_message() writes, in bytes; longer messages are cut (at a UTF-8 boundary).
inline constexpr std::size_t kMaxMessageLength{480U};

/// Formats the message of @p record — its format with each "{}" replaced by the next argument, by exactly the
/// rules of takt::format_log_record() — into @p out, without the time, the level and the final '\n' that
/// takt::format_log_record() puts around it. No allocation; not for the real-time path (it formats).
///
/// The result is the bytes that takt::format_log_record() writes for base after its first two
/// space-separated fields ("<seconds>.<nanoseconds> <LEVEL> "), without the trailing '\n', cut to
/// min(out.size(), kMaxMessageLength) bytes by utf8_prefix_bytes() (text/width.hpp). A null format gives "".
/// @return the number of bytes written (no terminator).
[[nodiscard]] std::size_t format_message(const Record& record, takt::Span<char> out) noexcept;

/// A drained record, as the draining thread sees it. @ref message is valid only during the sink's call; it is
/// not sanitised yet (LogStore::add() does that).
struct Entry final {
    takt::TimePoint time;
    Level level{Level::kInfo};
    std::string_view message;
};

/// Receives the drained entries; runs on the draining thread.
using EntrySink = void (*)(const Entry& entry, void* context) noexcept;

/// A log channel from any number of producer threads to one draining thread.
///
/// Threads:
/// - log(), trace() … fatal(): any thread, any number at once. Real-time safe: no allocation, no lock, no I/O,
///   no formatting; a bounded copy of sizeof(Record) bytes and at most MaxAttempts CAS rounds (MpmcQueue). A
///   record below min_level() is skipped before the clock is read. When the queue is full, or too contended
///   for MaxAttempts rounds, the record is dropped and counted (dropped()), and log() returns at once.
/// - drain(): one thread at a time (the view's), never real-time: it formats.
/// - set_min_level(), set_enabled_levels(), min_level(), enabled(), dropped(): any thread.
///
/// The object embeds Capacity cells of taktwerk's MpmcQueue (each sizeof(Record) rounded up to whole cache
/// lines): give it static storage duration. Capacity must be a power of two, at least 2.
template <std::size_t Capacity, std::uint32_t MaxAttempts = 64U>
class Logger final {
public:
    constexpr explicit Logger(const Level min_level = Level::kTrace) noexcept
        : min_level_{min_level}, enabled_{mask_from_id(min_level)} {}
    ~Logger() = default;
    Logger(const Logger&) = delete;
    Logger(Logger&&) = delete;
    Logger& operator=(const Logger&) = delete;
    Logger& operator=(Logger&&) = delete;

    /// Queues a record of @p level with the current MonotonicClock time. @p format must be a string literal.
    /// @pre format != nullptr
    template <typename... Args>
    void log(const Level level, const char* const format, const Args&... args) noexcept TAKT_NONBLOCKING {
        static_assert(sizeof...(Args) <= takt::kMaxLogArguments, "a record holds at most kMaxLogArguments");
        if (enabled(level)) {
            push(takt::MonotonicClock::now(), level, format, args...);
        }
    }

    /// Like log(), with a time the caller already has (deterministic tests, a cycle's own timestamp).
    template <typename... Args>
    void log_at(const takt::TimePoint time, const Level level, const char* const format,
                const Args&... args) noexcept TAKT_NONBLOCKING {
        static_assert(sizeof...(Args) <= takt::kMaxLogArguments, "a record holds at most kMaxLogArguments");
        if (enabled(level)) {
            push(time, level, format, args...);
        }
    }

    template <typename... Args>
    void trace(const char* const format, const Args&... args) noexcept TAKT_NONBLOCKING {
        log(Level::kTrace, format, args...);
    }
    template <typename... Args>
    void debug(const char* const format, const Args&... args) noexcept TAKT_NONBLOCKING {
        log(Level::kDebug, format, args...);
    }
    template <typename... Args>
    void info(const char* const format, const Args&... args) noexcept TAKT_NONBLOCKING {
        log(Level::kInfo, format, args...);
    }
    template <typename... Args>
    void warn(const char* const format, const Args&... args) noexcept TAKT_NONBLOCKING {
        log(Level::kWarn, format, args...);
    }
    template <typename... Args>
    void error(const char* const format, const Args&... args) noexcept TAKT_NONBLOCKING {
        log(Level::kError, format, args...);
    }
    template <typename... Args>
    void fatal(const char* const format, const Args&... args) noexcept TAKT_NONBLOCKING {
        log(Level::kFatal, format, args...);
    }

    /// Records below @p level are skipped from now on (relaxed: producers see it within a few calls). "Below" is
    /// by id: the built-in levels in their order, and the user's own levels (ids 6 and up) after FATAL. To follow a
    /// levels file's order, use set_enabled_levels(levels.mask_from(level)) (level_set.hpp) instead.
    void set_min_level(const Level level) noexcept TAKT_NONBLOCKING {
        min_level_.store(level, std::memory_order_relaxed);
        enabled_.store(mask_from_id(level), std::memory_order_relaxed);
    }

    /// Records of the levels whose bit (1 << level_index()) is set in @p mask are queued from now on, the others
    /// skipped. min_level() is left as it was.
    void set_enabled_levels(const std::uint32_t mask) noexcept TAKT_NONBLOCKING {
        enabled_.store(mask, std::memory_order_relaxed);
    }

    [[nodiscard]] Level min_level() const noexcept TAKT_NONBLOCKING {
        return min_level_.load(std::memory_order_relaxed);
    }

    /// @return true if a record of @p level would be queued.
    [[nodiscard]] bool enabled(const Level level) const noexcept TAKT_NONBLOCKING {
        const std::size_t index{level_index(level)};
        return (index < kMaxLevels) && ((enabled_.load(std::memory_order_relaxed) & (1U << index)) != 0U);
    }

    /// Records dropped so far because the queue was full or too contended (not those below min_level()).
    [[nodiscard]] std::uint64_t dropped() const noexcept TAKT_NONBLOCKING {
        return dropped_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept {
        return Capacity;
    }

    /// The draining thread only. Pops at most @p max_records records in queue order, formats each with
    /// format_message() into a buffer of kMaxMessageLength bytes on the stack, and passes it to @p sink.
    /// @pre sink != nullptr
    /// @return the number of records passed to @p sink.
    std::size_t drain(const EntrySink sink, void* const context, const std::size_t max_records) noexcept {
        TAKT_ASSERT(sink != nullptr);
        std::size_t drained{0U};
        if (sink != nullptr) {
            std::array<char, kMaxMessageLength> buffer{};
            Record record{};
            bool more{true};
            while (more && (drained < max_records)) {
                more = queue_.try_pop(record);
                if (more) {
                    const std::size_t length{format_message(record, takt::Span<char>{buffer.data(), buffer.size()})};
                    const Entry entry{record.base.time, record.level, std::string_view{buffer.data(), length}};
                    sink(entry, context);
                    ++drained;
                }
            }
        }
        return drained;
    }

private:
    /// Bits of the ids from @p level's up.
    [[nodiscard]] static constexpr std::uint32_t mask_from_id(const Level level) noexcept {
        const std::size_t first{level_index(level)};
        constexpr std::uint32_t kAll{(1U << kMaxLevels) - 1U};
        return (first < kMaxLevels) ? (kAll & ~((1U << first) - 1U)) : 0U;
    }

    template <typename... Args>
    void push(const takt::TimePoint time, const Level level, const char* const format,
              const Args&... args) noexcept TAKT_NONBLOCKING {
        TAKT_ASSERT(format != nullptr);
        constexpr std::uint8_t kArgumentCount{static_cast<std::uint8_t>(sizeof...(Args))};
        const Record record{
            takt::LogRecord{time, format, takt::LogLevel::kDebug, kArgumentCount, {{takt::LogArgument{args}...}}},
            level};
        if (!queue_.try_push(record)) {
            dropped_.fetch_add(1U, std::memory_order_relaxed);  // Many producers: a read-modify-write is needed.
        }
    }

    takt::MpmcQueue<Record, Capacity, MaxAttempts> queue_{};
    alignas(takt::kCacheLineSize) std::atomic<std::uint64_t> dropped_{0U};
    std::atomic<Level> min_level_;
    std::atomic<std::uint32_t> enabled_;
};

}  // namespace logw

#endif  // LOGW_LOG_LOGGER_HPP
