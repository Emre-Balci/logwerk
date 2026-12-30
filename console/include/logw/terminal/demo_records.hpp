/// @file demo_records.hpp
/// @brief The records `demo` logs (logwerk and logwerk-gui): a deterministic generator and one record of a
///        kind that fits each level, with the weights TRACE 30, DEBUG 25, INFO 25, WARN 12, ERROR 6, FATAL 2.

#ifndef LOGW_TERMINAL_DEMO_RECORDS_HPP
#define LOGW_TERMINAL_DEMO_RECORDS_HPP

#include <array>
#include <cstddef>
#include <cstdint>

#include "logw/level/level.hpp"
#include "logw/log/logger.hpp"

namespace logw {

/// A small deterministic generator (a 64-bit LCG), so that each thread's sequence is repeatable.
class DemoRandom final {
public:
    explicit DemoRandom(const std::uint64_t seed) noexcept : state_{(seed * 2862933555777941757ULL) + 1ULL} {}

    /// @return a number in 0 … bound - 1. @pre bound > 0
    [[nodiscard]] std::uint32_t below(const std::uint32_t bound) noexcept {
        state_ = (state_ * 6364136223846793005ULL) + 1442695040888963407ULL;
        return static_cast<std::uint32_t>((state_ >> 33U) % bound);
    }

private:
    std::uint64_t state_;
};

/// Picks a level with the weights TRACE 30, DEBUG 25, INFO 25, WARN 12, ERROR 6, FATAL 2 (of 100).
inline Level pick_demo_level(DemoRandom& random) noexcept {
    constexpr std::array<std::uint32_t, kLevelCount> kCumulative{{30U, 55U, 80U, 92U, 98U, 100U}};
    const std::uint32_t roll{random.below(100U)};
    std::size_t index{0U};
    while ((index < (kLevelCount - 1U)) && (roll >= kCumulative[index])) {
        ++index;
    }
    return level_from_index(index);
}

/// Logs one record of a kind that fits its level into @p log (any thread: logwerk's producer path). With
/// @p custom_levels > 0 (the user's own levels in use, ids custom_level(0) …), one record in 8 is of one of them,
/// picked evenly.
template <std::size_t Capacity, std::uint32_t MaxAttempts>
void log_demo_record(Logger<Capacity, MaxAttempts>& log, const std::uint32_t worker, const std::uint64_t sequence,
                     DemoRandom& random, const std::size_t custom_levels = 0U) noexcept {
    if ((custom_levels > 0U) && (random.below(8U) == 0U)) {
        const std::size_t count{(custom_levels < kMaxCustomLevels) ? custom_levels : kMaxCustomLevels};
        log.log(custom_level(random.below(static_cast<std::uint32_t>(count))), "worker {} event {} at a level of yours",
                worker, sequence);
        return;
    }
    const Level level{pick_demo_level(random)};
    const std::uint32_t value{random.below(1000U)};
    switch (level) {
        case Level::kTrace:
            log.trace("worker {} tick {}", worker, sequence);
            break;
        case Level::kDebug:
            log.debug("cache lookup key={} hit={}", value, (value % 3U) != 0U);
            break;
        case Level::kInfo:
            log.info("request {} served by worker {} in {} ms", sequence, worker, value % 250U);
            break;
        case Level::kWarn:
            log.warn("queue depth {} above the limit of {}", 500U + value, 500U);
            break;
        case Level::kError:
            log.error("connection {} reset by peer (worker {})", value, worker);
            break;
        case Level::kFatal:
            log.fatal("worker {} stopped: watchdog expired after {} ms", worker, 1000U + value);
            break;
    }
}

}  // namespace logw

#endif  // LOGW_TERMINAL_DEMO_RECORDS_HPP
