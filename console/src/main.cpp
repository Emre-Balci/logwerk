/// @file main.cpp
/// @brief logwerk: the terminal front end.
///
///   logwerk help          lists the commands
///   logwerk help <name>   shows how to use one command
///   logwerk version       prints the version

#include <cstdio>
#include <string_view>

#include "commands.hpp"
#include "takt/cli/command_line.hpp"
#include "takt/core/status.hpp"

namespace {

void write_stdout(const std::string_view text) noexcept {
    static_cast<void>(std::fwrite(text.data(), 1U, text.size(), stdout));
}

}  // namespace

int main(const int argc, const char* const* const argv) {
    takt::CommandLine<logw::console::kCommandCount> cli{};
    const takt::CommandOutput out{&write_stdout};
    takt::Status status{logw::console::add_commands(cli)};
    if (takt::is_ok(status)) {
        status = cli.execute(argc, argv, out);
    } else {
        out.line(std::string_view{"error: could not register the commands"});
    }
    return takt::is_ok(status) ? 0 : 1;
}
