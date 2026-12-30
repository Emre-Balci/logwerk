/// @file commands.hpp
/// @brief The commands of the logwerk tool.

#ifndef LOGW_CONSOLE_COMMANDS_HPP
#define LOGW_CONSOLE_COMMANDS_HPP

#include <cstddef>

#include "takt/cli/command_line.hpp"
#include "takt/core/status.hpp"

namespace logw::console {

/// Room for the commands that add_commands() registers.
inline constexpr std::size_t kCommandCount{16U};

/// Registers every command of the tool.
/// @return kOk, or the first error of takt::CommandRegistry::add().
[[nodiscard]] takt::Status add_commands(takt::CommandRegistry& registry) noexcept;

/// `logwerk demo [options]` (demo.cpp).
[[nodiscard]] takt::Status run_demo(const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept;

/// `logwerk tail <file | -> [options]` (tail_command.cpp).
[[nodiscard]] takt::Status run_tail(const takt::CommandArguments& arguments, const takt::CommandOutput& out) noexcept;

}  // namespace logw::console

#endif  // LOGW_CONSOLE_COMMANDS_HPP
