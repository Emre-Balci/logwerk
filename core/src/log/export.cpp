#include "logw/log/export.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/level/level.hpp"
#include "logw/log/columns.hpp"
#include "logw/text/width.hpp"
#include "takt/containers/span.hpp"
#include "takt/file/file.hpp"
#include "takt/numeric/integer.hpp"

namespace logw {
namespace {

constexpr std::int64_t kMinuteMilliseconds{60000};
constexpr std::int64_t kDayMilliseconds{86400000};
constexpr std::int64_t kDaysPerEra{146097};
constexpr std::int64_t kDaysFromEpochToCivil{719468};

[[nodiscard]] char digit(const std::uint32_t value) noexcept {
    return static_cast<char>(static_cast<std::uint32_t>('0') + value);
}

void write_two_digits(const std::uint32_t value, DateTimeText& text, const std::size_t offset) noexcept {
    text[offset] = digit(value / 10U);
    text[offset + 1U] = digit(value % 10U);
}

struct CivilDate final {
    std::int64_t year{0};
    std::uint32_t month{0U};
    std::uint32_t day{0U};
};

/// Howard Hinnant's "civil from days": the proleptic Gregorian date of @p days days after 1970-01-01.
[[nodiscard]] CivilDate civil_from_days(const std::int64_t days) noexcept {
    const std::int64_t shifted{days + kDaysFromEpochToCivil};
    const std::int64_t era{((shifted >= 0) ? shifted : (shifted - (kDaysPerEra - 1))) / kDaysPerEra};
    const std::int64_t day_of_era{shifted - (era * kDaysPerEra)};
    const std::int64_t year_of_era{(day_of_era - (day_of_era / 1460) + (day_of_era / 36524) - (day_of_era / 146096)) /
                                   365};
    const std::int64_t day_of_year{day_of_era - ((365 * year_of_era) + (year_of_era / 4) - (year_of_era / 100))};
    const std::int64_t month_prime{((5 * day_of_year) + 2) / 153};
    const std::int64_t day{day_of_year - (((153 * month_prime) + 2) / 5) + 1};
    const std::int64_t month{(month_prime < 10) ? (month_prime + 3) : (month_prime - 9)};
    const std::int64_t year{(year_of_era + (era * 400)) + ((month <= 2) ? 1 : 0)};
    return CivilDate{year, static_cast<std::uint32_t>(month), static_cast<std::uint32_t>(day)};
}

[[nodiscard]] takt::Span<const std::uint8_t> bytes_of(const std::string& text) noexcept {
    return takt::Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

void append_csv_text(const std::string_view text, std::string& out) noexcept {
    out.push_back('"');
    if (!text.empty()) {
        const char first{text[0U]};
        if ((first == '=') || (first == '+') || (first == '-') || (first == '@')) {
            out.push_back('\'');
        }
    }
    for (const char character : text) {
        if (character == '"') {
            out.push_back('"');
        }
        out.push_back(character);
    }
    out.push_back('"');
}

/// Writes everything gathered in @p chunk and empties it.
[[nodiscard]] takt::Status write_chunk(takt::File& file, std::string& chunk) noexcept {
    const takt::Status status{file.write_all(bytes_of(chunk))};
    if (takt::is_ok(status)) {
        chunk.clear();
    }
    return status;
}

}  // namespace

DateTimeText format_date_time(const std::int64_t unix_ms, const std::int32_t utc_offset_minutes) noexcept {
    // Saturating: a time near INT64_MIN or INT64_MAX (a bad record) shows as the first or last date, not overflow.
    const std::int64_t offset_ms{
        takt::saturating_mul(static_cast<std::int64_t>(utc_offset_minutes), kMinuteMilliseconds)};
    const std::int64_t shifted{std::clamp(takt::saturating_add(unix_ms, offset_ms), kMinDateTimeMs, kMaxDateTimeMs)};

    // Floor division, so that t = -1 is the last millisecond of 1969-12-31.
    std::int64_t days{shifted / kDayMilliseconds};
    std::int64_t time_of_day{shifted % kDayMilliseconds};
    if (time_of_day < 0) {
        time_of_day += kDayMilliseconds;
        --days;
    }

    const CivilDate date{civil_from_days(days)};
    const std::uint32_t milliseconds{static_cast<std::uint32_t>(time_of_day % 1000)};
    const std::int64_t seconds{time_of_day / 1000};
    const std::uint32_t hours{static_cast<std::uint32_t>(seconds / 3600)};
    const std::uint32_t minutes{static_cast<std::uint32_t>((seconds / 60) % 60)};
    const std::uint32_t secs{static_cast<std::uint32_t>(seconds % 60)};
    const std::uint32_t year{static_cast<std::uint32_t>(date.year)};

    DateTimeText text{};
    write_two_digits(year / 100U, text, 0U);
    write_two_digits(year % 100U, text, 2U);
    text[4U] = '-';
    write_two_digits(date.month, text, 5U);
    text[7U] = '-';
    write_two_digits(date.day, text, 8U);
    text[10U] = ' ';
    write_two_digits(hours, text, 11U);
    text[13U] = ':';
    write_two_digits(minutes, text, 14U);
    text[16U] = ':';
    write_two_digits(secs, text, 17U);
    text[19U] = '.';
    text[20U] = digit(milliseconds / 100U);
    text[21U] = digit((milliseconds / 10U) % 10U);
    text[22U] = digit(milliseconds % 10U);
    return text;
}

ExportColumns export_columns(const LogStore& store) noexcept {
    ExportColumns columns{};
    columns.names = store.column_names();
    for (std::size_t i{0U}; i < kMaxColumns; ++i) {
        columns.widths[i] = store.column_width(i);
    }
    return columns;
}

void begin_export(const ExportFormat format, std::string& out, const ExportColumns& columns) noexcept {
    if (format == ExportFormat::kCsv) {
        out.append(kUtf8Bom);
        if (columns.names.empty()) {
            out.append(kCsvHeader);
        } else {
            out.append("time,level,");
            for (const std::string& name : columns.names) {
                append_csv_text(name, out);
                out.push_back(',');
            }
            out.append("message\r\n");
        }
    }
}

void append_export_line(const ExportFormat format, const StoredLine& line, const std::int32_t utc_offset_minutes,
                        std::string& out, const LevelSet& levels, const ExportColumns& columns) noexcept {
    if ((format != ExportFormat::kText) && (format != ExportFormat::kCsv)) {
        return;
    }
    const DateTimeText date{format_date_time(line.unix_ms, utc_offset_minutes)};
    const std::string_view level{levels.name(line.level)};
    const std::size_t width{levels.name_width()};
    if (format == ExportFormat::kText) {
        out.append(date.data(), date.size());
        out.push_back(' ');
        out.append(level);
        out.append((level.size() < width) ? (width - level.size()) : 0U, ' ');
        out.push_back(' ');
        for (std::size_t i{0U}; (i < columns.names.size()) && (i < kMaxColumns); ++i) {
            const std::size_t column_width{columns.widths[i]};
            if (column_width > 0U) {
                const std::size_t used{fit(line.columns.at(i), column_width, out)};
                out.append(((used < column_width) ? (column_width - used) : 0U) + 1U, ' ');
            }
        }
        out.append(line.text);
        out.push_back('\n');
    } else {
        out.append(date.data(), date.size());
        out.push_back(',');
        out.append(level);
        out.push_back(',');
        for (std::size_t i{0U}; (i < columns.names.size()) && (i < kMaxColumns); ++i) {
            append_csv_text(line.columns.at(i), out);
            out.push_back(',');
        }
        append_csv_text(line.text, out);
        out.append("\r\n");
    }
}

takt::Status export_to_file(const char* const path, const ExportFormat format, const LogStore& store,
                            const FilteredLines& shown, const std::int32_t utc_offset_minutes) noexcept {
    if (path == nullptr) {
        return takt::Status::kInvalidArgument;
    }
    takt::File file{};
    takt::Status status{
        file.open(path, takt::FileOptions{takt::FileAccess::kWriteOnly, takt::FileCreation::kCreateOrTruncate})};
    if (!takt::is_ok(status)) {
        return status;
    }

    std::string chunk{};
    chunk.reserve(kExportChunkBytes);
    const ExportColumns columns{export_columns(store)};
    begin_export(format, chunk, columns);
    for (std::size_t i{0U}; i < shown.size(); ++i) {
        append_export_line(format, store.line(shown.store_index(i, store)), utc_offset_minutes, chunk, store.levels(),
                           columns);
        if (chunk.size() >= kExportChunkBytes) {
            status = write_chunk(file, chunk);
            if (!takt::is_ok(status)) {
                return status;
            }
        }
    }
    if (!chunk.empty()) {
        status = write_chunk(file, chunk);
    }
    const takt::Status close_status{file.close()};
    return takt::is_ok(status) ? close_status : status;
}

}  // namespace logw
