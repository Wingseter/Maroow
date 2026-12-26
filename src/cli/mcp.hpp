#pragma once

#include <string>
#include <vector>

namespace marrow::cli {

/**
 * @brief `marrow mcp [<project.marrow>]`: the Model Context Protocol over stdin and stdout.
 *
 * Every tool call runs one `marrow` command as a process of its own and returns what it printed,
 * so a client of this server gets what the command gives and nothing else.
 *
 * @param arguments The command line after the program name, starting with `mcp`.
 * @return The exit code of the process.
 */
int run_mcp_server(const std::vector<std::string>& arguments);

} // namespace marrow::cli
