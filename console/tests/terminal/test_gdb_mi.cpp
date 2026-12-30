// gdb_mi.hpp: gdb's machine interface records and the quoting of commands' arguments.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "logw/terminal/gdb_mi.hpp"
#include "takt/core/status.hpp"
#include "test_framework.hpp"

namespace {

bool is_empty_record(const logw::MiRecord& record) {
    return record.kind == logw::MiRecordKind::kPrompt && record.token == -1 && record.klass.empty() &&
           record.text.empty() && record.nodes.empty();
}

void make_dirty(logw::MiRecord& record) {
    record.kind = logw::MiRecordKind::kResult;
    record.token = 7;
    record.klass = "old";
    record.text = "old";
    record.nodes.emplace_back();
}

logw::MiRecord parse_ok(const std::string_view line) {
    logw::MiRecord record{};
    CHECK(logw::parse_mi_record(line, record) == takt::Status::kOk);
    return record;
}

void expect_error(const std::string_view line, const takt::Status expected) {
    logw::MiRecord record{};
    make_dirty(record);
    CHECK(logw::parse_mi_record(line, record) == expected);
    CHECK(is_empty_record(record));
}

std::string repeated(const std::size_t count, const char character) {
    return std::string(count, character);
}

}  // namespace

TEST_CASE(gdb_mi_placeholder) {
    const logw::MiRecord record{};
    CHECK(record.kind == logw::MiRecordKind::kPrompt);
    CHECK(record.token == -1);
    CHECK(record.klass.empty());
    CHECK(record.text.empty());
    CHECK(record.nodes.empty());
}

TEST_CASE(gdb_mi_done) {
    const logw::MiRecord record{parse_ok("^done")};
    CHECK(record.kind == logw::MiRecordKind::kResult);
    CHECK(record.token == -1);
    CHECK(record.klass == "done");
    CHECK(record.text.empty());
    REQUIRE(record.nodes.size() == 1U);
    CHECK(record.nodes[0].kind == logw::MiValueKind::kTuple);
    CHECK(record.nodes[0].name.empty());
    CHECK(logw::mi_children(record, 0U).empty());
}

TEST_CASE(gdb_mi_prompt) {
    const std::array<std::string_view, 3U> lines{"(gdb) ", "(gdb)", "(gdb)\r"};
    for (const std::string_view line : lines) {
        const logw::MiRecord record{parse_ok(line)};
        CHECK(record.kind == logw::MiRecordKind::kPrompt);
        CHECK(record.token == -1);
        CHECK(record.klass.empty());
        CHECK(record.text.empty());
        CHECK(record.nodes.empty());
    }
}

TEST_CASE(gdb_mi_carriage_return_is_ignored) {
    const logw::MiRecord record{parse_ok("^done\r")};
    CHECK(record.kind == logw::MiRecordKind::kResult);
    CHECK(record.klass == "done");
    CHECK(record.nodes.size() == 1U);
}

TEST_CASE(gdb_mi_token) {
    const logw::MiRecord running{parse_ok("13^running")};
    CHECK(running.kind == logw::MiRecordKind::kResult);
    CHECK(running.token == 13);
    CHECK(running.klass == "running");

    const logw::MiRecord exit{parse_ok("20^exit")};
    CHECK(exit.kind == logw::MiRecordKind::kResult);
    CHECK(exit.token == 20);
    CHECK(exit.klass == "exit");
}

TEST_CASE(gdb_mi_async_records) {
    const logw::MiRecord running{parse_ok("*running,thread-id=\"all\"")};
    CHECK(running.kind == logw::MiRecordKind::kExec);
    CHECK(running.klass == "running");
    CHECK(logw::mi_text(running, 0U, "thread-id") == "all");

    const logw::MiRecord created{parse_ok(R"(=thread-created,id="2",group-id="i1")")};
    CHECK(created.kind == logw::MiRecordKind::kNotify);
    CHECK(created.klass == "thread-created");
    CHECK(logw::mi_text(created, 0U, "id") == "2");
    CHECK(logw::mi_text(created, 0U, "group-id") == "i1");

    const logw::MiRecord download{parse_ok("+download,section=\".text\"")};
    CHECK(download.kind == logw::MiRecordKind::kStatus);
    CHECK(download.klass == "download");
    CHECK(logw::mi_text(download, 0U, "section") == ".text");
}

TEST_CASE(gdb_mi_streams) {
    const logw::MiRecord console{parse_ok(R"(~"Reading symbols from ./crash...\n")")};
    CHECK(console.kind == logw::MiRecordKind::kConsole);
    CHECK(console.klass.empty());
    CHECK(console.text == "Reading symbols from ./crash...\n");
    CHECK(console.nodes.empty());

    const logw::MiRecord target{parse_ok("@\"hello\"")};
    CHECK(target.kind == logw::MiRecordKind::kTarget);
    CHECK(target.text == "hello");
    CHECK(target.nodes.empty());

    const logw::MiRecord log{parse_ok(R"(&"warning: x\n")")};
    CHECK(log.kind == logw::MiRecordKind::kLog);
    CHECK(log.text == "warning: x\n");
    CHECK(log.nodes.empty());

    const logw::MiRecord split{parse_ok(R"(~"\nThread ")")};
    CHECK(split.kind == logw::MiRecordKind::kConsole);
    CHECK(split.text == "\nThread ");
}

TEST_CASE(gdb_mi_breakpoint) {
    const logw::MiRecord record{
        parse_ok(R"(12^done,bkpt={number="1",type="breakpoint",line="5",thread-groups=["i1"],times="0"})")};
    CHECK(record.token == 12);
    const std::uint32_t bkpt{logw::mi_child(record, 0U, "bkpt")};
    REQUIRE(bkpt != logw::kNoMiNode);
    CHECK(record.nodes[bkpt].kind == logw::MiValueKind::kTuple);
    CHECK(logw::mi_text(record, bkpt, "number") == "1");
    CHECK(logw::mi_text(record, bkpt, "type") == "breakpoint");
    CHECK(logw::mi_text(record, bkpt, "line") == "5");
    CHECK(logw::mi_text(record, bkpt, "times") == "0");

    const std::uint32_t groups{logw::mi_child(record, bkpt, "thread-groups")};
    REQUIRE(groups != logw::kNoMiNode);
    CHECK(record.nodes[groups].kind == logw::MiValueKind::kList);
    const std::vector<std::uint32_t> children{logw::mi_children(record, groups)};
    REQUIRE(children.size() == 1U);
    CHECK(record.nodes[children[0]].kind == logw::MiValueKind::kString);
    CHECK(record.nodes[children[0]].name.empty());
    CHECK(record.nodes[children[0]].text == "i1");
}

TEST_CASE(gdb_mi_stack_frames) {
    const logw::MiRecord record{
        parse_ok("14^done,stack=[frame={level=\"0\",addr=\"0x0000000008001225\",func=\"divide\",file=\"crash.c\","
                 "fullname=\"/src/crash.c\",line=\"5\",arch=\"i386:x86-64\"},frame={level=\"1\","
                 "addr=\"0x00000000080012e6\",func=\"main\",file=\"crash.c\",fullname=\"/src/crash.c\",line=\"12\","
                 "arch=\"i386:x86-64\"}]")};
    CHECK(record.token == 14);
    const std::uint32_t stack{logw::mi_child(record, 0U, "stack")};
    REQUIRE(stack != logw::kNoMiNode);
    CHECK(record.nodes[stack].kind == logw::MiValueKind::kList);
    const std::vector<std::uint32_t> frames{logw::mi_children(record, stack)};
    REQUIRE(frames.size() == 2U);
    CHECK(record.nodes[frames[0]].name == "frame");
    CHECK(record.nodes[frames[0]].kind == logw::MiValueKind::kTuple);
    CHECK(record.nodes[frames[1]].name == "frame");
    CHECK(record.nodes[frames[1]].kind == logw::MiValueKind::kTuple);
    CHECK(logw::mi_text(record, frames[0], "func") == "divide");
    CHECK(logw::mi_text(record, frames[0], "line") == "5");
    CHECK(logw::mi_text(record, frames[1], "func") == "main");
    CHECK(logw::mi_text(record, frames[1], "line") == "12");
}

TEST_CASE(gdb_mi_variables) {
    const logw::MiRecord record{parse_ok(R"(16^done,variables=[{name="p",arg="1",type="int *",value="0x0"}])")};
    const std::uint32_t variables{logw::mi_child(record, 0U, "variables")};
    REQUIRE(variables != logw::kNoMiNode);
    CHECK(record.nodes[variables].kind == logw::MiValueKind::kList);
    const std::vector<std::uint32_t> children{logw::mi_children(record, variables)};
    REQUIRE(children.size() == 1U);
    CHECK(record.nodes[children[0]].name.empty());
    CHECK(record.nodes[children[0]].kind == logw::MiValueKind::kTuple);
    CHECK(logw::mi_text(record, children[0], "name") == "p");
    CHECK(logw::mi_text(record, children[0], "arg") == "1");
    CHECK(logw::mi_text(record, children[0], "type") == "int *");
    CHECK(logw::mi_text(record, children[0], "value") == "0x0");
}

TEST_CASE(gdb_mi_empty_containers) {
    const logw::MiRecord record{parse_ok("^done,a={},b=[]")};
    const std::uint32_t tuple{logw::mi_child(record, 0U, "a")};
    const std::uint32_t list{logw::mi_child(record, 0U, "b")};
    REQUIRE(tuple != logw::kNoMiNode);
    REQUIRE(list != logw::kNoMiNode);
    CHECK(record.nodes[tuple].kind == logw::MiValueKind::kTuple);
    CHECK(record.nodes[list].kind == logw::MiValueKind::kList);
    CHECK(logw::mi_children(record, tuple).empty());
    CHECK(logw::mi_children(record, list).empty());
}

TEST_CASE(gdb_mi_error_result) {
    const logw::MiRecord record{parse_ok(R"(^error,msg="No symbol \"q\" in current context.")")};
    CHECK(record.kind == logw::MiRecordKind::kResult);
    CHECK(record.klass == "error");
    CHECK(logw::mi_text(record, 0U, "msg") == "No symbol \"q\" in current context.");
}

TEST_CASE(gdb_mi_breakpoint_at_several_places) {
    const logw::MiRecord record{parse_ok(R"(^done,bkpt={number="1",addr="<MULTIPLE>"},{number="1.1"},{number="1.2"})")};
    REQUIRE(record.nodes[0U].first_child != logw::kNoMiNode);
    const std::vector<std::uint32_t> children{logw::mi_children(record, 0U)};
    REQUIRE(children.size() == 3U);
    CHECK(record.nodes[children[0]].name == "bkpt");
    CHECK(record.nodes[children[0]].kind == logw::MiValueKind::kTuple);
    CHECK(record.nodes[children[1]].name.empty());
    CHECK(record.nodes[children[1]].kind == logw::MiValueKind::kTuple);
    CHECK(record.nodes[children[2]].name.empty());
    CHECK(record.nodes[children[2]].kind == logw::MiValueKind::kTuple);
    CHECK(logw::mi_text(record, children[1], "number") == "1.1");
    CHECK(logw::mi_text(record, children[2], "number") == "1.2");
}

TEST_CASE(gdb_mi_stopped_frame) {
    const logw::MiRecord record{
        parse_ok("*stopped,reason=\"signal-received\",signal-name=\"SIGSEGV\",frame={addr=\"0x1\",func=\"divide\","
                 "args=[{name=\"p\",value=\"0x0\"}],file=\"crash.c\",line=\"5\"},thread-id=\"1\","
                 "stopped-threads=\"all\",core=\"0\"")};
    CHECK(record.kind == logw::MiRecordKind::kExec);
    CHECK(record.klass == "stopped");
    CHECK(logw::mi_text(record, 0U, "reason") == "signal-received");
    CHECK(logw::mi_text(record, 0U, "signal-name") == "SIGSEGV");
    CHECK(logw::mi_text(record, 0U, "thread-id") == "1");
    CHECK(logw::mi_text(record, 0U, "core") == "0");
    const std::uint32_t frame{logw::mi_child(record, 0U, "frame")};
    REQUIRE(frame != logw::kNoMiNode);
    CHECK(logw::mi_text(record, frame, "func") == "divide");
    CHECK(logw::mi_text(record, frame, "file") == "crash.c");
    CHECK(logw::mi_text(record, frame, "line") == "5");
    const std::uint32_t args{logw::mi_child(record, frame, "args")};
    REQUIRE(args != logw::kNoMiNode);
    CHECK(record.nodes[args].kind == logw::MiValueKind::kList);
    const std::vector<std::uint32_t> values{logw::mi_children(record, args)};
    REQUIRE(values.size() == 1U);
    CHECK(record.nodes[values[0]].kind == logw::MiValueKind::kTuple);
    CHECK(logw::mi_text(record, values[0], "name") == "p");
    CHECK(logw::mi_text(record, values[0], "value") == "0x0");
}

TEST_CASE(gdb_mi_string_escapes) {
    const logw::MiRecord record{parse_ok(R"(~"a\tb\\c\"d\'e\303\251\q")")};
    CHECK(record.kind == logw::MiRecordKind::kConsole);
    CHECK(record.text == "a\tb\\c\"d'e\xC3\xA9q");
}

TEST_CASE(gdb_mi_trailing_text_is_ignored) {
    const logw::MiRecord record{parse_ok(R"(=tsv-created,name="trace_timestamp",initial="0"\n)")};
    CHECK(record.kind == logw::MiRecordKind::kNotify);
    CHECK(record.klass == "tsv-created");
    CHECK(logw::mi_text(record, 0U, "name") == "trace_timestamp");
    CHECK(logw::mi_text(record, 0U, "initial") == "0");
}

TEST_CASE(gdb_mi_real_lines) {
    struct RealLine final {
        const char* line;
        logw::MiRecordKind kind;
        const char* klass;
        std::int64_t token;
    };
    const std::array<RealLine, 11U> lines{{
        {"=thread-group-added,id=\"i1\"", logw::MiRecordKind::kNotify, "thread-group-added", -1},
        {R"(=tsv-created,name="trace_timestamp",initial="0"\n)", logw::MiRecordKind::kNotify, "tsv-created", -1},
        {"=library-loaded,id=\"/lib64/ld-linux-x86-64.so.2\",target-name=\"/lib64/ld-linux-x86-64.so.2\",host-name="
         "\"/lib64/ld-linux-x86-64.so.2\",symbols-loaded=\"0\",thread-group=\"i1\",ranges=[{from="
         "\"0x00007fffff7b1100\",to=\"0x00007fffff7d3684\"}]",
         logw::MiRecordKind::kNotify, "library-loaded", -1},
        {"*stopped,frame={addr=\"0x00007fffff7b1100\",func=\"_start\",args=[],from=\"/lib64/ld-linux-x86-64.so.2\","
         "arch=\"i386:x86-64\"},thread-id=\"1\",stopped-threads=\"all\",core=\"0\"",
         logw::MiRecordKind::kExec, "stopped", -1},
        {"12^done,bkpt={number=\"1\",type=\"breakpoint\",disp=\"keep\",enabled=\"y\",addr=\"0x0000000008001225\","
         "func=\"divide\",file=\"crash.c\",fullname=\"/src/crash.c\",line=\"5\",thread-groups=[\"i1\"],times=\"0\","
         "original-location=\"crash.c:5\"}",
         logw::MiRecordKind::kResult, "done", 12},
        {"=breakpoint-modified,bkpt={number=\"1\",type=\"breakpoint\",disp=\"keep\",enabled=\"y\","
         "addr=\"0x0000000008001225\",func=\"divide\",file=\"crash.c\",fullname=\"/src/crash.c\",line=\"5\","
         "thread-groups=[\"i1\"],times=\"1\",original-location=\"crash.c:5\"}",
         logw::MiRecordKind::kNotify, "breakpoint-modified", -1},
        {"*stopped,reason=\"breakpoint-hit\",disp=\"keep\",bkptno=\"1\",frame={addr=\"0x0000000008001225\","
         "func=\"divide\",args=[{name=\"p\",value=\"0x83d6a67615d2dd00\"}],file=\"crash.c\","
         "fullname=\"/src/crash.c\",line=\"5\",arch=\"i386:x86-64\"},thread-id=\"1\",stopped-threads=\"all\","
         "core=\"0\"",
         logw::MiRecordKind::kExec, "stopped", -1},
        {"14^done,stack=[frame={level=\"0\",addr=\"0x0000000008001225\",func=\"divide\",file=\"crash.c\","
         "fullname=\"/src/crash.c\",line=\"5\",arch=\"i386:x86-64\"},frame={level=\"1\","
         "addr=\"0x00000000080012e6\",func=\"main\",file=\"crash.c\",fullname=\"/src/crash.c\",line=\"12\","
         "arch=\"i386:x86-64\"}]",
         logw::MiRecordKind::kResult, "done", 14},
        {"15^done,threads=[{id=\"1\",target-id=\"Thread 10873.10873\",name=\"crash\",frame={level=\"0\","
         "addr=\"0x0000000008001225\",func=\"divide\",args=[{name=\"p\",value=\"0x83d6a67615d2dd00\"}],"
         "file=\"crash.c\",fullname=\"/src/crash.c\",line=\"5\",arch=\"i386:x86-64\"},state=\"stopped\","
         "core=\"0\"},{id=\"2\",target-id=\"Thread 10873.10888\",name=\"crash\",frame={level=\"0\","
         "addr=\"0x00007fffff65d23f\",func=\"__GI___clock_nanosleep\",args=[{name=\"clock_id\",value=\"0\"},"
         "{name=\"clock_id@entry\",value=\"0\"},{name=\"flags\",value=\"0\"},{name=\"flags@entry\",value=\"0\"},"
         "{name=\"req\",value=\"0x7fffff55fea0\"},{name=\"req@entry\",value=\"0x7fffff55fea0\"},"
         "{name=\"rem\",value=\"0x7fffff55fea0\"},{name=\"rem@entry\",value=\"0x7fffff55fea0\"}],"
         "file=\"../sysdeps/unix/sysv/linux/clock_nanosleep.c\",fullname=\"/src/crash.c\",line=\"78\","
         "arch=\"i386:x86-64\"},state=\"stopped\",core=\"0\"}],current-thread-id=\"1\"",
         logw::MiRecordKind::kResult, "done", 15},
        {"18^done,BreakpointTable={nr_rows=\"1\",nr_cols=\"6\",hdr=[{width=\"7\",alignment=\"-1\","
         "col_name=\"number\",colhdr=\"Num\"},{width=\"14\",alignment=\"-1\",col_name=\"type\",colhdr=\"Type\"},"
         "{width=\"4\",alignment=\"-1\",col_name=\"disp\",colhdr=\"Disp\"},{width=\"3\",alignment=\"-1\","
         "col_name=\"enabled\",colhdr=\"Enb\"},{width=\"18\",alignment=\"-1\",col_name=\"addr\",colhdr=\"Address\"},"
         "{width=\"40\",alignment=\"2\",col_name=\"what\",colhdr=\"What\"}],body=[bkpt={number=\"1\","
         "type=\"breakpoint\",disp=\"keep\",enabled=\"y\",addr=\"0x0000000008001225\",func=\"divide\","
         "file=\"crash.c\",fullname=\"/src/crash.c\",line=\"5\",thread-groups=[\"i1\"],times=\"1\","
         "original-location=\"crash.c:5\"}]}",
         logw::MiRecordKind::kResult, "done", 18},
        {"*stopped,reason=\"signal-received\",signal-name=\"SIGSEGV\",signal-meaning=\"Segmentation fault\","
         "frame={addr=\"0x0000000008001235\",func=\"divide\",args=[{name=\"p\",value=\"0x0\"}],file=\"crash.c\","
         "fullname=\"/src/crash.c\",line=\"5\",arch=\"i386:x86-64\"},thread-id=\"1\",stopped-threads=\"all\","
         "core=\"0\"",
         logw::MiRecordKind::kExec, "stopped", -1},
    }};

    for (const RealLine& real : lines) {
        const logw::MiRecord record{parse_ok(real.line)};
        CHECK(record.kind == real.kind);
        CHECK(record.klass == real.klass);
        CHECK(record.token == real.token);
    }
}

TEST_CASE(gdb_mi_errors) {
    const std::array<std::string_view, 16U> lines{
        "",
        "12",
        "12x",
        "^",
        "^done,",
        "^done,x",
        "^done,x=",
        "^done,x=\"abc",
        "^done,x={a=\"1\"",
        "^done,x=[\"1\"}",
        "^done,x=\"1\"}",
        "~abc",
        "hello",
        "^done,x={a=\"1\",}",
        "(gdb)x",
        "^done,x=[\"1\"",
    };
    for (const std::string_view line : lines) {
        expect_error(line, takt::Status::kInvalidArgument);
    }
}

TEST_CASE(gdb_mi_name_limits) {
    const std::string max_class{repeated(logw::kMaxMiNameBytes, 'c')};
    const std::string too_long{repeated(logw::kMaxMiNameBytes + 1U, 'c')};
    const logw::MiRecord class_record{parse_ok("^" + max_class)};
    CHECK(class_record.kind == logw::MiRecordKind::kResult);
    CHECK(class_record.klass == max_class);
    expect_error("^" + too_long, takt::Status::kInvalidArgument);

    const std::string max_name{repeated(logw::kMaxMiNameBytes, 'n')};
    const logw::MiRecord name_record{parse_ok("^done," + max_name + "=\"1\"")};
    CHECK(logw::mi_text(name_record, 0U, max_name) == "1");
    expect_error("^done," + too_long + "=\"1\"", takt::Status::kInvalidArgument);
}

TEST_CASE(gdb_mi_line_limit) {
    const std::string largest{"~\"" + repeated(logw::kMaxMiLineBytes - 3U, 'a') + "\""};
    REQUIRE(largest.size() == logw::kMaxMiLineBytes);
    const logw::MiRecord record{parse_ok(largest)};
    CHECK(record.kind == logw::MiRecordKind::kConsole);
    CHECK(record.text.size() == logw::kMaxMiLineBytes - 3U);

    const std::string too_long{"~\"" + repeated(logw::kMaxMiLineBytes - 2U, 'a') + "\""};
    REQUIRE(too_long.size() == logw::kMaxMiLineBytes + 1U);
    expect_error(too_long, takt::Status::kResourceLimit);
}

TEST_CASE(gdb_mi_depth_limit) {
    const std::string deepest{"^done,x=" + repeated(logw::kMaxMiDepth, '[') + repeated(logw::kMaxMiDepth, ']')};
    const logw::MiRecord record{parse_ok(deepest)};
    CHECK(logw::mi_child(record, 0U, "x") != logw::kNoMiNode);

    const std::string too_deep{"^done,x=" + repeated(logw::kMaxMiDepth + 1U, '[') +
                               repeated(logw::kMaxMiDepth + 1U, ']')};
    expect_error(too_deep, takt::Status::kResourceLimit);
}

TEST_CASE(gdb_mi_node_limit) {
    std::string full{"^done,x=["};
    for (std::size_t index{0U}; index < logw::kMaxMiNodes - 2U; ++index) {
        if (index > 0U) {
            full.push_back(',');
        }
        full += "\"a\"";
    }
    full.push_back(']');
    const logw::MiRecord record{parse_ok(full)};
    CHECK(record.nodes.size() == logw::kMaxMiNodes);

    std::string too_many{"^done,x=["};
    for (std::size_t index{0U}; index < logw::kMaxMiNodes; ++index) {
        if (index > 0U) {
            too_many.push_back(',');
        }
        too_many += "\"a\"";
    }
    too_many.push_back(']');
    expect_error(too_many, takt::Status::kResourceLimit);
}

TEST_CASE(gdb_mi_lookup) {
    const logw::MiRecord record{parse_ok(R"(^done,a="1",a="2",t={b="3"})")};
    CHECK(logw::mi_text(record, 0U, "a") == "1");
    CHECK(logw::mi_child(record, logw::kNoMiNode, "a") == logw::kNoMiNode);
    CHECK(logw::mi_child(record, 99U, "a") == logw::kNoMiNode);
    CHECK(logw::mi_child(record, 0U, "missing") == logw::kNoMiNode);
    const std::uint32_t string_node{logw::mi_child(record, 0U, "a")};
    REQUIRE(string_node != logw::kNoMiNode);
    CHECK(logw::mi_child(record, string_node, "x") == logw::kNoMiNode);
    CHECK(logw::mi_text(record, 0U, "t").empty());
    CHECK(logw::mi_text(record, 99U, "a").empty());
    CHECK(logw::mi_children(record, logw::kNoMiNode).empty());
    CHECK(logw::mi_children(record, 99U).empty());
    CHECK(logw::mi_children(record, string_node).empty());
}

TEST_CASE(gdb_mi_quote) {
    CHECK(logw::mi_quote("a b") == "\"a b\"");
    CHECK(logw::mi_quote("C:\\x \"y\"") == "\"C:\\\\x \\\"y\\\"\"");
    CHECK(logw::mi_quote("") == "\"\"");
    CHECK(logw::mi_quote("l1\nl2\tt\r") == "\"l1\\nl2\\tt\\r\"");
    CHECK(logw::mi_quote("\xC3\xA9") == "\"\xC3\xA9\"");
}

TEST_CASE(gdb_mi_quote_round_trip) {
    const std::array<std::string_view, 5U> texts{"a b", R"(C:\x "y")", "", "l1\nl2\tt\r", "\xC3\xA9"};
    for (const std::string_view text : texts) {
        const std::string line{"~" + logw::mi_quote(text)};
        const logw::MiRecord record{parse_ok(line)};
        CHECK(record.kind == logw::MiRecordKind::kConsole);
        CHECK(record.text == text);
    }
}
