# One program per parser: libFuzzer supplies main() and the input loop. The merge gate builds them (gate/gate.toml).
# Without this, libFuzzer does not see which code of the parsers an input reaches, and only guesses.
target_compile_options(logw-core PRIVATE -fsanitize=fuzzer-no-link)

function(logw_add_fuzzer name)
    add_executable(fuzz_${name} fuzz_${name}.cpp)
    target_link_libraries(fuzz_${name} PRIVATE logw::core ${LOGW_TEST_OPTIONS})
    target_compile_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
    target_link_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
endfunction()

logw_add_fuzzer(line_format)
logw_add_fuzzer(levels)
logw_add_fuzzer(theme)
logw_add_fuzzer(text)
