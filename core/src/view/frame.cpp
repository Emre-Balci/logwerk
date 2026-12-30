#include "logw/view/frame.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/text/width.hpp"

namespace logw {
namespace {

void blank_cell(Cell& cell) noexcept {
    cell = Cell{};
}

/// Blanks @p index and, when @p index is half of a 2-cell character, its other half.
void clear_cell(std::vector<Cell>& cells, const std::size_t row_start, const std::size_t columns,
                const std::size_t index) noexcept {
    Cell& cell{cells[index]};
    const std::size_t column{index - row_start};
    if ((cell.width == 0U) && (column > 0U)) {
        Cell& left{cells[index - 1U]};
        if (left.width == 2U) {
            blank_cell(left);
        }
    } else if ((cell.width == 2U) && ((column + 1U) < columns)) {
        blank_cell(cells[index + 1U]);
    } else {
        // The cell has no other half.
    }
    blank_cell(cell);
}

void write_cell(Cell& cell, const std::string_view text, const std::size_t begin, const std::size_t end,
                const std::uint32_t width, const Style style) noexcept {
    const std::size_t length{end - begin};
    for (std::size_t i{0U}; i < length; ++i) {
        cell.bytes[i] = text[begin + i];
    }
    cell.length = static_cast<std::uint8_t>(length);
    cell.width = static_cast<std::uint8_t>(width);
    cell.style = style;
}

void append_mark(Cell& cell, const std::string_view text, const std::size_t begin, const std::size_t end) noexcept {
    std::size_t length{static_cast<std::size_t>(cell.length)};
    for (std::size_t i{begin}; i < end; ++i) {
        cell.bytes[length] = text[i];
        ++length;
    }
    cell.length = static_cast<std::uint8_t>(length);
}

[[nodiscard]] std::uint32_t sgr_color(const Color color, const bool background) noexcept {
    const std::uint32_t value{static_cast<std::uint32_t>(color)};
    const std::uint32_t base{(value <= 8U) ? (29U + value) : (81U + value)};
    return base + (background ? 10U : 0U);
}

void append_sgr(std::string& out, const Style& style) noexcept {
    out.append("\x1b[0");
    if (style.bold) {
        out.append(";1");
    }
    if (style.dim) {
        out.append(";2");
    }
    if (style.foreground != Color::kDefault) {
        out.append(";");
        out.append(std::to_string(sgr_color(style.foreground, false)));
    }
    if (style.background != Color::kDefault) {
        out.append(";");
        out.append(std::to_string(sgr_color(style.background, true)));
    }
    out.append("m");
}

void append_cell_text(std::string& out, const Cell& cell) noexcept {
    out.append(cell.bytes.data(), cell.length);
}

}  // namespace

takt::Status Frame::resize(const Size size) noexcept {
    if ((size.columns > kMaxFrameColumns) || (size.rows > kMaxFrameRows)) {
        return takt::Status::kInvalidArgument;
    }

    cells_.assign(static_cast<std::size_t>(size.columns) * static_cast<std::size_t>(size.rows), Cell{});
    size_ = size;
    return takt::Status::kOk;
}

Size Frame::size() const noexcept {
    return size_;
}

void Frame::clear() noexcept {
    for (Cell& cell : cells_) {
        blank_cell(cell);
    }
}

std::uint32_t Frame::put(const std::uint32_t x, const std::uint32_t y, const std::string_view text, const Style style,
                         const std::uint32_t max_columns) noexcept {
    if ((x >= size_.columns) || (y >= size_.rows)) {
        return 0U;
    }

    const std::size_t row_start{static_cast<std::size_t>(y) * static_cast<std::size_t>(size_.columns)};
    const std::size_t columns{static_cast<std::size_t>(size_.columns)};
    std::uint32_t written{0U};
    std::size_t last_cell{0U};
    bool has_last_cell{false};
    std::size_t position{0U};
    while (position < text.size()) {
        std::size_t next{position};
        const char32_t code_point{decode_utf8(text, next)};
        const std::uint32_t width{cell_width(code_point)};
        const std::size_t cell_x{static_cast<std::size_t>(x) + static_cast<std::size_t>(written)};

        if (width == 0U) {
            const std::size_t length{next - position};
            if (has_last_cell && ((static_cast<std::size_t>(cells_[last_cell].length) + length) <= kCellBytes)) {
                append_mark(cells_[last_cell], text, position, next);
            }
            position = next;
            continue;
        }

        if (((written + width) > max_columns) || ((cell_x + static_cast<std::size_t>(width)) > columns)) {
            break;
        }

        const std::size_t index{row_start + cell_x};
        clear_cell(cells_, row_start, columns, index);
        if (width == 2U) {
            clear_cell(cells_, row_start, columns, index + 1U);
        }
        write_cell(cells_[index], text, position, next, width, style);
        if (width == 2U) {
            Cell continuation{};
            continuation.length = 0U;
            continuation.width = 0U;
            continuation.style = style;
            cells_[index + 1U] = continuation;
        }

        last_cell = index;
        has_last_cell = true;
        written += width;
        position = next;
    }

    return written;
}

const Cell& Frame::at(const std::uint32_t x, const std::uint32_t y) const noexcept {
    return cells_[(static_cast<std::size_t>(y) * static_cast<std::size_t>(size_.columns)) + x];
}

std::string Frame::row_text(const std::uint32_t y) const noexcept {
    const std::size_t row_start{static_cast<std::size_t>(y) * static_cast<std::size_t>(size_.columns)};
    std::string text{};
    for (std::size_t column{0U}; column < static_cast<std::size_t>(size_.columns); ++column) {
        const Cell& cell{cells_[row_start + column]};
        if (cell.width != 0U) {
            text.append(cell.bytes.data(), cell.length);
        }
    }
    return text;
}

void encode_frame(const Frame& frame, const EncodeOptions& options, std::string& out) noexcept {
    out.clear();
    if (options.clear_screen) {
        out.append("\x1b[2J");
    }

    const Size size{frame.size()};
    if ((size.columns == 0U) || (size.rows == 0U)) {
        return;
    }

    for (std::uint32_t y{0U}; y < size.rows; ++y) {
        out.append("\x1b[");
        out.append(std::to_string(y + 1U));
        out.append(";1H");

        if (options.color == ColorMode::kNone) {
            for (std::uint32_t x{0U}; x < size.columns; ++x) {
                const Cell& cell{frame.at(x, y)};
                if (cell.width != 0U) {
                    append_cell_text(out, cell);
                }
            }
            continue;
        }

        Style previous{};
        bool has_previous{false};
        for (std::uint32_t x{0U}; x < size.columns; ++x) {
            const Cell& cell{frame.at(x, y)};
            if (cell.width == 0U) {
                continue;
            }
            if (!has_previous || (cell.style != previous)) {
                append_sgr(out, cell.style);
                previous = cell.style;
                has_previous = true;
            }
            append_cell_text(out, cell);
        }
        out.append("\x1b[0m");
    }
}

}  // namespace logw
