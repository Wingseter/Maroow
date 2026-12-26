#pragma once

#include <string>
#include <string_view>

#include "marrow/runtime/json.hpp"

namespace marrow::cli {

/**
 * @brief Finds the first argument of `command`, or of a command in its batch, that does not
 * fit the schema `marrow help` prints for it.
 *
 * The dispatcher ignores a name it does not know and most values of a wrong type, so such a
 * mistake would become an edit that nobody asked for.
 *
 * @return Which argument it is and what it takes, or an empty text.
 */
std::string arguments_problem(std::string_view command, const runtime::json::Value& args);

/// @brief The same check for one object of arguments and one schema. `name` is what takes them.
std::string value_problem(
    const runtime::json::Value& value,
    const runtime::json::Value& schema,
    std::string_view name);

} // namespace marrow::cli
