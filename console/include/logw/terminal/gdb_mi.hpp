/// @file gdb_mi.hpp
/// @brief gdb's machine interface (GDB/MI: `gdb --interpreter=mi2`), read a line at a time: the records gdb writes,
///        and the quoting of what logwerk writes to it. For the Debugger window. Text only.
///
/// Each line gdb writes in MI is one record (gdb's manual, "GDB/MI Output Syntax"):
/// @code
///   [token] "^" class ("," result)*    a command's result: done, running, connected, error, exit
///   [token] "*" class ("," result)*    exec async: stopped, running
///   [token] "+" class ("," result)*    status async: download, ...
///   [token] "=" class ("," result)*    notify async: thread-created, breakpoint-modified, library-loaded, ...
///   "~" c-string                       console stream: what gdb's own command line would print
///   "@" c-string                       target stream: the program's output, when gdb has it
///   "&" c-string                       log stream: gdb's messages (the commands' errors among them)
///   "(gdb)"                            the prompt: the end of a batch of records
///   result = name "=" value; value = c-string | "{" results "}" (a tuple) | "[" values or results "]" (a list)
/// @endcode
/// For example (gdb 9.2, a program stopped at a breakpoint, `-stack-list-frames` with the token 14):
/// @code
///   14^done,stack=[frame={level="0",func="divide",file="crash.c",line="5"},frame={level="1",func="main"}]
///   *stopped,reason="signal-received",signal-name="SIGSEGV",frame={addr="0x1235",func="divide",args=[{name="p",
///   value="0x0"}],file="crash.c",line="5"},thread-id="1",stopped-threads="all"
///   ~"5\tstatic int divide(int* p) { return *p + 1; }\n"
/// @endcode
/// A record is parsed into a flat array of nodes (no tree of allocations, no recursion: an explicit stack of at most
/// kMaxMiDepth open tuples and lists). Consumer side; not for real-time threads.

#ifndef LOGW_TERMINAL_GDB_MI_HPP
#define LOGW_TERMINAL_GDB_MI_HPP

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "takt/core/status.hpp"

namespace logw {

/// Limits of parse_mi_record().
inline constexpr std::size_t kMaxMiLineBytes{1048576U};  ///< A longer line is refused (1 MiB).
inline constexpr std::size_t kMaxMiNodes{65536U};        ///< Values in one record.
inline constexpr std::size_t kMaxMiDepth{32U};           ///< Tuples and lists open at once.
inline constexpr std::size_t kMaxMiNameBytes{256U};      ///< A result's name; a class.

/// No node (MiNode::first_child, next; what mi_child() finds when there is none).
inline constexpr std::uint32_t kNoMiNode{0xFFFFFFFFU};

enum class MiRecordKind : std::uint8_t {
    kResult,   ///< ^
    kExec,     ///< *
    kStatus,   ///< +
    kNotify,   ///< =
    kConsole,  ///< ~
    kTarget,   ///< @
    kLog,      ///< &
    kPrompt,   ///< (gdb)
};

enum class MiValueKind : std::uint8_t {
    kString,
    kTuple,
    kList,
};

/// One value of a record (MiRecord::nodes): a string, or a tuple or a list whose children are found by first_child,
/// then each child's next.
struct MiNode final {
    MiValueKind kind{MiValueKind::kString};
    std::string name{};  ///< The result's name ("frame"); empty for a value in a list of values.
    std::string text{};  ///< kString: the string's text, its escapes undone.
    std::uint32_t first_child{kNoMiNode};
    std::uint32_t next{kNoMiNode};  ///< The next value of the same tuple or list.
};

/// One line of gdb's MI output.
struct MiRecord final {
    MiRecordKind kind{MiRecordKind::kPrompt};
    std::int64_t token{-1};  ///< The digits before ^ * + = (0 … 999999999999999999), or -1 when there were none.
    std::string klass{};     ///< "done", "stopped", "thread-created", ...; empty for a stream and the prompt.
    std::string text{};      ///< A stream's text, its escapes undone; empty for the others.
    /// The values: nodes[0] is the record's results as a tuple (kTuple, name ""; its children the results, in order)
    /// for ^ * + = records — even with no result —, and empty for a stream or the prompt. A node's children come after
    /// it in the array, in the order they were read.
    std::vector<MiNode> nodes{};
};

/// Reads one line of gdb's MI output into @p record (replaced). The line comes without its '\n'; one '\r' at its end
/// is ignored. The rules:
/// - "(gdb)", then only spaces: kPrompt.
/// - '~', '@' or '&' then a c-string: kConsole, kTarget, kLog with its text; anything after the c-string's closing
///   quote is ignored.
/// - Otherwise: a token (0 … 18 decimal digits, none: -1), then '^', '*', '+' or '=', then the class (1 …
///   kMaxMiNameBytes ASCII letters, digits, '-' or '_', up to the first ',' or the line's end), then each ","
///   result.
/// - A result is a name (1 … kMaxMiNameBytes of ASCII letters, digits, '-', '_' or '.'), '=', and a value. In a tuple
///   or a list, a value that is not a name and '=' is taken as a result with an empty name (gdb's mi2 writes
///   `bkpt={...},{...}` for a breakpoint at several places, and lists of values: `thread-groups=["i1"]`).
/// - A value is a c-string ('"' ... '"'), a tuple ('{' results separated by ',' '}'; "{}" is empty) or a list ('['
///   values or results separated by ',' ']'; "[]" is empty).
/// - A c-string's escapes: \n, \t, \r, \", \\, \' and \ followed by 1 … 3 octal digits (a byte: "\303\251" is "é" in
///   UTF-8); a '\' before any other character keeps that character ("\q" is "q").
/// - Text after a complete record that is not a ',' is ignored (gdb 9 writes
///   `=tsv-created,name="trace_timestamp",initial="0"\n` with a backslash and an n after the last quote).
/// Examples (the lines raw, between ` `):
/// - `^done` → kResult, token -1, class "done", nodes = [tuple with no children].
/// - `12^done,bkpt={number="1",line="5",thread-groups=["i1"]}` → kResult, token 12, class "done"; nodes[0]'s one child
///   "bkpt" is a tuple whose children are "number" ("1"), "line" ("5") and "thread-groups", a list with one child
///   of name "" and text "i1".
/// - `~"Reading symbols from ./crash...\n"` → kConsole, text "Reading symbols from ./crash...\n" (a real newline).
/// - `*running,thread-id="all"` → kExec, class "running", one child "thread-id" = "all".
/// - `(gdb) ` → kPrompt.
/// @return kOk; kInvalidArgument for a line that is not a record — empty, no class, digits not followed by ^ * + =,
///         an unknown first character, a name without '=' and a value where a result is due at the top level, a
///         c-string without its closing quote, '{' or '[' not closed, a ']' or '}' that closes nothing or the wrong
///         one, a ',' with nothing after it — or for a name or class longer than kMaxMiNameBytes; kResourceLimit for
///         a line longer than kMaxMiLineBytes, more than kMaxMiNodes nodes, or more than kMaxMiDepth tuples and lists
///         open at once. On error @p record is a kPrompt with nothing in it.
[[nodiscard]] takt::Status parse_mi_record(std::string_view line, MiRecord& record) noexcept;

/// The child of the tuple or list @p node of @p record whose name is @p name (the first one), or kNoMiNode (also when
/// @p node is kNoMiNode or out of range, or a string).
[[nodiscard]] std::uint32_t mi_child(const MiRecord& record, std::uint32_t node, std::string_view name) noexcept;

/// The text of mi_child(record, node, name) when it is a string; "" otherwise.
[[nodiscard]] std::string_view mi_text(const MiRecord& record, std::uint32_t node, std::string_view name) noexcept;

/// The children of @p node in order (an empty list for kNoMiNode, out of range, or a string).
[[nodiscard]] std::vector<std::uint32_t> mi_children(const MiRecord& record, std::uint32_t node) noexcept;

/// @p text as an MI c-string, for a command's argument (a file's name, a console command): in double quotes, with
/// '\' as \\, '"' as \", a newline as \n, a carriage return as \r and a tab as \t; the other bytes as they are.
/// Examples (raw): `a b` → `"a b"`; `C:\x "y"` → `"C:\\x \"y\""`; `` → `""`.
[[nodiscard]] std::string mi_quote(std::string_view text) noexcept;

}  // namespace logw

#endif  // LOGW_TERMINAL_GDB_MI_HPP
