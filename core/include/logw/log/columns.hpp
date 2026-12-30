/// @file columns.hpp
/// @brief The extra columns of a line: the values a format file's named fields take (`{object}`, `{thread}`, …;
///        log/line_format.hpp), carried with the line through the inbox (log/inbox.hpp) to the store
///        (log/store.hpp), and shown between the level and the message.
///
/// Column i is the i-th distinct name of the format file (LineFormat::column_names), so that every line read
/// with that file has the same columns; a line whose pattern lacks a column, or a guessed line, has an empty value
/// there. Consumer side.

#ifndef LOGW_LOG_COLUMNS_HPP
#define LOGW_LOG_COLUMNS_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace logw {

/// Most columns a format file may name.
inline constexpr std::size_t kMaxColumns{8U};
/// Longest column name, in bytes.
inline constexpr std::size_t kMaxColumnNameBytes{24U};
/// Longest stored value of a column, in bytes, after sanitising (cut at a UTF-8 boundary).
inline constexpr std::size_t kMaxColumnValueBytes{256U};
/// Widest a column is shown, in terminal cells: a longer value is cut.
inline constexpr std::size_t kMaxColumnCells{32U};
static_assert((kMaxColumns * kMaxColumnValueBytes) <= UINT16_MAX, "ColumnValues::ends holds any end");

/// The values of one line's columns as views into some text (the line read, or the inbox's copy); index i is
/// column i, and a column without a value is empty.
using ColumnViews = std::array<std::string_view, kMaxColumns>;

/// The values of one line's columns, held: their texts one after another in @p text, value i ending at ends[i].
struct ColumnValues final {
    std::string text;
    std::array<std::uint16_t, kMaxColumns> ends{};
    std::uint8_t count{0U};  ///< Values held: columns at or after it are empty.

    /// Value @p index, or empty for index >= count.
    [[nodiscard]] std::string_view at(const std::size_t index) const noexcept {
        if (index >= count) {
            return std::string_view{};
        }
        const std::size_t begin{(index == 0U) ? 0U : ends[index - 1U]};
        const std::size_t end{ends[index]};
        return ((begin <= end) && (end <= text.size())) ? std::string_view{text}.substr(begin, end - begin)
                                                        : std::string_view{};
    }
};

}  // namespace logw

#endif  // LOGW_LOG_COLUMNS_HPP
