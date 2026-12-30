// A program for test_gdb_run.cpp to debug: two lines, then a crash in crash_here(). Built without taktwerk's options
// (no sanitizers: gdbserver runs it), on Linux only.
#include <cstdio>

namespace {

[[gnu::noinline]] int crash_here(int* const pointer) {
    return *pointer + 1;  // A null pointer: SIGSEGV.
}

}  // namespace

int main(const int argc, char** const /*argv*/) {
    static_cast<void>(std::printf("INFO helper starting\n"));
    static_cast<void>(std::printf("WARN helper about to crash\n"));
    static_cast<void>(std::fflush(stdout));
    int value{argc};
    int* volatile pointer{(argc > 99) ? &value : nullptr};  // Never &value: the compiler cannot know that.
    return crash_here(pointer);
}
