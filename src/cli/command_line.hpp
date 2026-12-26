#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "marrow/runtime/json.hpp"

namespace marrow::cli {

/** `marrow <command> <project> …` as typed; which options a command accepts is not checked. */
struct CommandLine {
    std::string command;
    std::filesystem::path project_path;
    /// The file `run` reads, or `-` for stdin. Empty for every other command.
    std::string input;
    runtime::json::Value args{runtime::json::Value::Object{}, {}};
    bool dry_run{false};
    std::optional<double> lock_wait_seconds;
};

/// @return `false` with the reason in `error_out` when the line does not follow the grammar.
bool parse_command_line(
    const std::vector<std::string>& arguments,
    CommandLine* command_line_out,
    std::string* error_out);

} // namespace marrow::cli
