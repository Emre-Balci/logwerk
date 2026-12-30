/// @file autosave.hpp
/// @brief Saving every line that arrives to files as it goes: each time N lines have gathered they are written,
///        in export's formats (log/export.hpp), to one main file and, for the levels chosen, a file per level.
///
/// The files of a main path "logs/app.txt":
///     logs/app.txt            every line (AutoSaveConfig::all_lines)
///     logs/app.ERROR.txt      the ERROR lines, when ERROR is in AutoSaveConfig::level_files
/// With AutoSaveMode::kNewFile each batch of N lines goes into a file of its own, numbered from 1 (4 digits at
/// least), after the numbers already taken: "logs/app-0001.txt", "logs/app-0002.txt", "logs/app.ERROR-0001.txt".
/// The path's extension chooses the format: ".csv" (any case) is CSV, anything else (or none) is text.
///
/// A CSV file holds one header (its columns), so lines are never appended under another: when a file to be
/// written is not empty and does not start with the header this run would write (an earlier run had other columns,
/// or the file is not one of ours), the lines go instead into the next numbered file no file has yet
/// ("logs/app-0001.csv", as kNewFile numbers them), created with the header — in kAppend too, which then goes on
/// appending to that numbered file. When the columns change during a run, the lines gathered are written first
/// (under the old header, an incomplete batch included), and the next lines therefore go into a new numbered file.
/// When every number up to AutoSaveConfig::max_number is taken, nothing is written: autosave stops with
/// kResourceLimit (error(), error_file() the last number's path) instead of adding to a file already there.
///
/// Every line counts towards the file it goes to: the main file is written after every N lines, the ERROR file
/// after every N ERROR lines. stop() writes what has gathered, fewer than N lines included, so nothing is lost when
/// autosave is stopped or the window closes. Consumer side: it allocates and writes files, on the thread that adds
/// the lines.

#ifndef LOGW_LOG_AUTOSAVE_HPP
#define LOGW_LOG_AUTOSAVE_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "logw/level/level.hpp"
#include "logw/level/level_set.hpp"
#include "logw/log/export.hpp"
#include "logw/log/store.hpp"
#include "takt/core/status.hpp"

namespace logw {

enum class AutoSaveMode : std::uint8_t {
    kAppend,   ///< Each batch is appended to the same file (created when missing).
    kNewFile,  ///< Each batch goes into a new numbered file.
};

/// Most lines a batch may hold.
inline constexpr std::uint32_t kMaxAutoSaveEvery{1000000U};
/// Longest main path, in bytes.
inline constexpr std::size_t kMaxAutoSavePathBytes{4096U};
/// The text gathered for one file is written once it exceeds this, even before its batch is complete (into the
/// same file: a kNewFile file still ends up with N lines), so that memory stays bounded whatever N is.
inline constexpr std::size_t kAutoSavePendingBytes{std::size_t{4U} * 1024U * 1024U};
/// The highest file number: when all are taken, autosave stops (kResourceLimit).
inline constexpr std::uint32_t kMaxAutoSaveFileNumber{999999U};

struct AutoSaveConfig final {
    std::string path;            ///< The main file; 1 … kMaxAutoSavePathBytes bytes.
    std::uint32_t every{1000U};  ///< N: lines per batch, 1 … kMaxAutoSaveEvery.
    AutoSaveMode mode{AutoSaveMode::kAppend};
    bool all_lines{true};                              ///< The main file gets every line.
    std::uint32_t level_files{0U};                     ///< Bit i: the level with id i gets a file of its own.
    std::uint32_t max_number{kMaxAutoSaveFileNumber};  ///< The highest file number, 1 … kMaxAutoSaveFileNumber.
};

/// The path of the file of @p level_name ("" for the main file) and, for kNewFile, of @p number (0 for none):
/// the level's name — with each character other than A-Z, a-z, 0-9, '_' and '-' replaced by '_' — is put before
/// the extension after a '.', then the number after a '-' with at least 4 digits. The extension is the part from
/// the last '.' of the last path component (none when that component has no '.', or only a leading one).
/// Examples: ("logs/app.txt", "ERROR", 0) → "logs/app.ERROR.txt"; ("app.csv", "", 12) → "app-0012.csv";
/// ("app", "WARN", 3) → "app.WARN-0003"; ("my.dir/app", "", 0) → "my.dir/app".
[[nodiscard]] std::string autosave_file_path(std::string_view path, std::string_view level_name,
                                             std::uint32_t number) noexcept;

/// The format the main path @p path chooses: kCsv for an extension ".csv" in any case, else kText.
[[nodiscard]] ExportFormat autosave_format(std::string_view path) noexcept;

class AutoSave final {
public:
    AutoSave() noexcept = default;

    /// Checks @p config, writes what an earlier start() gathered (stop()), then starts saving with it.
    /// No file is created until its first batch is written.
    /// @return kOk; kInvalidArgument for an empty path, every outside 1 … kMaxAutoSaveEvery, max_number outside
    ///         1 … kMaxAutoSaveFileNumber, or nothing to save (neither all_lines nor a level file); kResourceLimit
    ///         for a longer path. Then it is stopped.
    [[nodiscard]] takt::Status start(const AutoSaveConfig& config) noexcept;

    /// Takes one line just added to a store: formats it (append_export_line(), with @p levels and @p columns) for
    /// the main file and for its level's file, as the configuration asks; a file whose batch is then complete is
    /// written (kNewFile; kAppend waits for commit()), and one that gathered more than kAutoSavePendingBytes too.
    /// Nothing while stopped.
    /// A CSV file starts with begin_export()'s header for @p columns when it is created (or found empty).
    /// @return kOk; on a file error that error (kResourceLimit when no file number is free, kAlreadyExists when a
    ///         numbered file appeared, with another header, as it was chosen), and autosave stops (error() keeps
    ///         it, the lines gathered in every file are lost). A CSV file whose header differs is not an error (see
    ///         the file comment).
    [[nodiscard]] takt::Status add(const StoredLine& line, std::int32_t utc_offset_minutes, const LevelSet& levels,
                                   const ExportColumns& columns) noexcept;

    /// Writes the complete batches gathered by add() since the last commit (kAppend): call it once after a group of
    /// add()s (a frame), so that a small N does not open a file per line. The lines of an incomplete batch wait.
    /// @return as add().
    [[nodiscard]] takt::Status commit() noexcept;

    /// Takes the lines added to @p store since it had @p total_before lines in all (LogStore::total()) and the
    /// generation @p generation_before: the newest min(store.total() - total_before, store.size()) lines, oldest
    /// first, with store.levels() and export_columns(store) — none when store.generation() changed (the store was
    /// cleared, or init() again) — then commit(). Lines already gone from the history are not seen: add no more
    /// lines between two calls than the store holds (history_lines). Nothing while stopped.
    /// @return as add() and commit().
    [[nodiscard]] takt::Status add_new_lines(const LogStore& store, std::uint64_t total_before,
                                             std::uint64_t generation_before, std::int32_t utc_offset_minutes) noexcept;

    /// Writes everything gathered, incomplete batches included, then stops. Safe to call when stopped.
    /// @return kOk; the first file error (as add(): what was still gathered is lost).
    takt::Status stop() noexcept;

    [[nodiscard]] bool active() const noexcept;
    [[nodiscard]] const AutoSaveConfig& config() const noexcept;
    /// Lines written to the main file, or to the level files when there is no main file, since start().
    [[nodiscard]] std::uint64_t saved_lines() const noexcept;
    /// The last file written to ("" before the first write).
    [[nodiscard]] const std::string& last_file() const noexcept;
    /// The error that stopped autosave, kOk otherwise; start() resets it.
    [[nodiscard]] takt::Status error() const noexcept;
    /// The file of that error.
    [[nodiscard]] const std::string& error_file() const noexcept;

private:
    /// One file, or series of numbered files: the main one (index 0) or a level's (1 + its id).
    struct Target final {
        std::string pending;              // Formatted lines not written yet.
        std::uint32_t pending_lines{0U};  // Lines in pending.
        std::size_t ready_bytes{0U};      // kAppend: the bytes of pending that make complete batches.
        std::uint32_t ready_lines{0U};    // kAppend: the lines in those bytes.
        std::uint32_t in_batch{0U};       // Lines of the current batch, written or not.
        std::uint32_t number{0U};         // kNewFile: the current file's number, 0 before the first.
        bool file_started{false};         // kNewFile: the current numbered file exists (its header is written).
        std::string level_name;           // "" for the main file.
    };

    [[nodiscard]] takt::Status write(std::size_t index, std::size_t bytes, std::uint32_t lines) noexcept;
    /// Sets target.number to the first number after it that no file has. @return false when every number up to
    /// config_.max_number is taken.
    [[nodiscard]] bool next_free_number(Target& target) const noexcept;
    /// Writes every target's pending lines (complete batches or not). @return kOk or the first error (as add()).
    [[nodiscard]] takt::Status flush() noexcept;
    [[nodiscard]] takt::Status fail(takt::Status status, const std::string& path) noexcept;

    AutoSaveConfig config_{};
    ExportFormat format_{ExportFormat::kText};
    bool active_{false};
    std::array<Target, kMaxLevels + 1U> targets_{};
    ExportColumns columns_{};  // The columns of the last line added: a new CSV file's header.
    std::uint64_t saved_lines_{0U};
    std::string last_file_;
    takt::Status error_{takt::Status::kOk};
    std::string error_file_;
};

}  // namespace logw

#endif  // LOGW_LOG_AUTOSAVE_HPP
