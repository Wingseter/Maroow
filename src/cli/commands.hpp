#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "marrow/editor/agent_dispatch.hpp"
#include "marrow/runtime/json.hpp"

namespace marrow::cli {

/// @brief Returns the registry row of `name`, or null when no operation has that name.
const editor::AgentOperationDescriptor* find_operation(std::string_view name) noexcept;

/// @brief Why `marrow` does not run an operation of the registry; empty for any other name.
std::string_view reason_unsupported(std::string_view name) noexcept;

/// @brief The whole of `marrow help`: grammar, rules and one line per operation.
std::string overview_text();

/// @brief `marrow help <name>` for an operation or a word of the command's own; empty for any
/// other name.
std::optional<runtime::json::Value> command_help(std::string_view name);

} // namespace marrow::cli
