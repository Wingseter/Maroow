#include "argument_check.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "commands.hpp"

namespace marrow::cli {

namespace json = marrow::runtime::json;

namespace {

const json::Value& member(const json::Value& object, std::string_view name) {
    return *json::find_member(object, name);
}

/// "a, b or c"
std::string joined(const std::vector<std::string>& texts, std::string_view last_separator) {
    std::string result;
    for (std::size_t index = 0U; index < texts.size(); ++index) {
        if (index > 0U) {
            result += index + 1U == texts.size() ? last_separator : ", ";
        }
        result += texts[index];
    }
    return result;
}

/// The type names of a schema, of which there are several where null is a value too.
std::vector<std::string> types_of(const json::Value& schema) {
    std::vector<std::string> types;
    const json::Value* type = json::find_member(schema, "type");
    if (type != nullptr && type->is_string()) {
        types.push_back(type->as_string());
    } else if (type != nullptr) {
        for (const json::Value& name : type->as_array()) {
            types.push_back(name.as_string());
        }
    }
    return types;
}

bool has_type(const json::Value& value, const json::Value& schema) {
    const std::vector<std::string> types = types_of(schema);
    return types.empty() || std::any_of(types.begin(), types.end(), [&](const std::string& type) {
        return type == json::type_name(value.type()) ||
            (type == "integer" && value.is_number() &&
             std::floor(value.as_number()) == value.as_number());
    });
}

/// " from 0 to 1", " of at least 0", " above 0" or nothing.
std::string limits_text(const json::Value& schema) {
    const auto limit = [&](std::string_view name) {
        const json::Value* value = json::find_member(schema, name);
        return value != nullptr ? json::serialize_compact(*value) : std::string();
    };
    const std::string minimum = limit("minimum");
    const std::string maximum = limit("maximum");
    if (!minimum.empty() && !maximum.empty()) {
        return " from " + minimum + " to " + maximum;
    }
    if (!minimum.empty()) {
        return " of at least " + minimum;
    }
    if (!maximum.empty()) {
        return " of at most " + maximum;
    }
    const std::string above = limit("exclusiveMinimum");
    return above.empty() ? std::string() : " above " + above;
}

/// "4 numbers", "1 to 4096 objects" or "strings", after "an array of ".
std::string items_text(const json::Value& schema) {
    const json::Value* items = json::find_member(schema, "items");
    if (const json::Value* first_items = json::find_member(schema, "prefixItems")) {
        items = &first_items->as_array().front();
    }
    std::string noun = "item";
    if (items != nullptr && !types_of(*items).empty()) {
        noun = types_of(*items).front();
    }
    if (noun == "integer") {
        noun = "whole number";
    }
    const json::Value* minimum = json::find_member(schema, "minItems");
    const json::Value* maximum = json::find_member(schema, "maxItems");
    std::string count;
    if (minimum != nullptr && maximum != nullptr) {
        const std::string most = json::serialize_compact(*maximum);
        count = json::serialize_compact(*minimum);
        count = (count == most ? most : count + " to " + most) + " ";
    } else if (minimum != nullptr) {
        count = "at least " + json::serialize_compact(*minimum) + " ";
    } else if (maximum != nullptr) {
        count = "at most " + json::serialize_compact(*maximum) + " ";
    }
    return count + noun + (count == "1 " || count == "at least 1 " ? "" : "s");
}

/// What a schema takes, to follow "must be".
std::string expected_text(const json::Value& schema) {
    std::vector<std::string> texts;
    if (const json::Value* forms = json::find_member(schema, "oneOf"); forms != nullptr) {
        for (const json::Value& form : forms->as_array()) {
            if (const std::string text = expected_text(form);
                std::find(texts.begin(), texts.end(), text) == texts.end()) {
                texts.push_back(text);
            }
        }
        return joined(texts, " or ");
    }
    if (const json::Value* choices = json::find_member(schema, "enum"); choices != nullptr) {
        for (const json::Value& choice : choices->as_array()) {
            texts.push_back(choice.as_string());
        }
        return joined(texts, " or ");
    }
    for (const std::string& type : types_of(schema)) {
        if (type == "boolean") {
            texts.push_back("true or false");
        } else if (type == "number") {
            texts.push_back("a number" + limits_text(schema));
        } else if (type == "integer") {
            texts.push_back("a whole number" + limits_text(schema));
        } else if (type == "string") {
            texts.push_back(
                json::find_member(schema, "minLength") != nullptr ? "a string that is not empty"
                                                                  : "a string");
        } else if (type == "array") {
            texts.push_back("an array of " + items_text(schema));
        } else {
            texts.push_back(type == "object" ? "an object" : type);
        }
    }
    return joined(texts, " or ");
}

/// The value a caller gave, without the contents of a large one.
std::string shown(const json::Value& value) {
    constexpr std::size_t kLongestText = 60U;
    if (value.is_array()) {
        const std::size_t count = value.as_array().size();
        return "an array of " + std::to_string(count) + (count == 1U ? " item" : " items");
    }
    if (value.is_object()) {
        return "an object";
    }
    return value.is_string() && value.as_string().size() > kLongestText
        ? "a string of " + std::to_string(value.as_string().size()) + " bytes"
        : json::serialize_compact(value);
}

/// Checks the keywords that say which values of its type a schema takes.
bool fits_limits(const json::Value& value, const json::Value& schema) {
    const auto limit = [&](std::string_view name, double fallback) {
        const json::Value* found = json::find_member(schema, name);
        return found != nullptr ? found->as_number() : fallback;
    };
    if (const json::Value* choices = json::find_member(schema, "enum"); choices != nullptr) {
        const auto& texts = choices->as_array();
        return value.is_string() && std::any_of(texts.begin(), texts.end(), [&](const auto& text) {
            return text.as_string() == value.as_string();
        });
    }
    if (value.is_number()) {
        const double number = value.as_number();
        return number >= limit("minimum", number) && number <= limit("maximum", number) &&
            (json::find_member(schema, "exclusiveMinimum") == nullptr ||
             number > limit("exclusiveMinimum", number));
    }
    if (value.is_string()) {
        return static_cast<double>(value.as_string().size()) >= limit("minLength", 0.0);
    }
    if (value.is_array()) {
        const double count = static_cast<double>(value.as_array().size());
        return count >= limit("minItems", count) && count <= limit("maxItems", count);
    }
    return true;
}

/// @param path Names `value`, such as `keys[0].time`; empty for the arguments as a whole.
/// @param command Whose arguments they are.
/// @return What is wrong with `value` or with something in it, or an empty text.
std::string problem_in(
    const json::Value& value,
    const json::Value& schema,
    const std::string& path,
    std::string_view command);

/// Unlike JSON Schema, an object whose schema lists properties takes no others, also where
/// `additionalProperties` is not there to say so: the operations ignore a name they do not know.
std::string unknown_name(
    const json::Value& object,
    const json::Value::Object& properties,
    const std::string& path,
    std::string_view command) {
    for (const auto& [name, unused] : object.as_object()) {
        if (properties.find(name) != properties.end()) {
            continue;
        }
        if (name == "dry_run") {
            return (path.empty() ? "" : path + ": ") +
                "Use --dry-run instead of a dry_run argument.";
        }
        std::vector<std::string> accepted;
        for (const auto& [accepted_name, unused_schema] : properties) {
            accepted.push_back(accepted_name);
        }
        return (path.empty() ? std::string(command) : path) + " takes no argument '" + name +
            "'; it takes " + (accepted.empty() ? "none" : joined(accepted, ", ")) + ".";
    }
    return {};
}

std::string problem_in_object(
    const json::Value& object,
    const json::Value& schema,
    const std::string& path,
    std::string_view command) {
    const json::Value* properties = json::find_member(schema, "properties");
    if (properties != nullptr) {
        std::string problem = unknown_name(object, properties->as_object(), path, command);
        if (!problem.empty()) {
            return problem;
        }
    }
    if (const json::Value* required = json::find_member(schema, "required")) {
        std::vector<std::string> missing;
        for (const json::Value& name : required->as_array()) {
            if (json::find_member(object, name.as_string()) == nullptr) {
                missing.push_back(
                    name.as_string() + " (" + expected_text(member(*properties, name.as_string())) +
                    ")");
            }
        }
        if (!missing.empty()) {
            return (path.empty() ? std::string(command) : path) + " needs " +
                joined(missing, " and ") + ".";
        }
    }
    for (const auto& [name, value] : object.as_object()) {
        const json::Value* value_schema = properties != nullptr
            ? json::find_member(*properties, name)
            : json::find_member(schema, "additionalProperties");
        if (value_schema != nullptr) {
            const std::string problem =
                problem_in(value, *value_schema, path.empty() ? name : path + "." + name, command);
            if (!problem.empty()) {
                return problem;
            }
        }
    }
    return {};
}

std::string problem_in_array(
    const json::Value& array,
    const json::Value& schema,
    const std::string& path,
    std::string_view command) {
    const json::Value* items = json::find_member(schema, "items");
    const json::Value* first_items = json::find_member(schema, "prefixItems");
    const bool unique = json::find_member(schema, "uniqueItems") != nullptr;
    std::set<std::string> seen;
    for (std::size_t index = 0U; index < array.as_array().size(); ++index) {
        const json::Value& item = array.as_array()[index];
        const std::string item_path = path + "[" + std::to_string(index) + "]";
        const json::Value* item_schema =
            first_items != nullptr && index < first_items->as_array().size()
            ? &first_items->as_array()[index]
            : items;
        const std::string problem = item_schema != nullptr
            ? problem_in(item, *item_schema, item_path, command)
            : std::string();
        if (!problem.empty()) {
            return problem;
        }
        if (unique && !seen.insert(json::serialize_compact(item)).second) {
            return item_path + " repeats " + shown(item) + ".";
        }
    }
    return {};
}

/// A value that fits none of the forms fails each for another reason. What helps is the
/// reason of the form it was meant as, which `kind` names where the forms are objects.
std::string problem_in_forms(
    const json::Value& value,
    const json::Value& schema,
    const std::string& path,
    std::string_view command) {
    const json::Value* kind = json::find_member(value, "kind");
    std::vector<std::string> kinds;
    for (const json::Value& form : member(schema, "oneOf").as_array()) {
        const json::Value* properties = json::find_member(form, "properties");
        if (properties != nullptr) {
            kinds.push_back(member(member(*properties, "kind"), "const").as_string());
            if (kind != nullptr && kind->is_string() && kind->as_string() == kinds.back()) {
                return problem_in(value, form, path, command);
            }
        } else if (has_type(value, form)) {
            const std::string problem = problem_in(value, form, path, command);
            if (problem.empty() || value.is_array()) {
                return problem;
            }
        }
    }
    if (kinds.empty() || !value.is_object()) {
        return path + " must be " + expected_text(schema) + ", not " + shown(value) + ".";
    }
    return kind == nullptr
        ? path + " needs kind (" + joined(kinds, " or ") + ")."
        : path + ".kind must be " + joined(kinds, " or ") + ", not " + shown(*kind) + ".";
}

std::string problem_in(
    const json::Value& value,
    const json::Value& schema,
    const std::string& path,
    std::string_view command) {
    if (json::find_member(schema, "oneOf") != nullptr) {
        return problem_in_forms(value, schema, path, command);
    }
    if (!has_type(value, schema) || !fits_limits(value, schema)) {
        return (path.empty() ? "The arguments of " + std::string(command) : path) + " must be " +
            expected_text(schema) + ", not " + shown(value) + ".";
    }
    if (value.is_object()) {
        return problem_in_object(value, schema, path, command);
    }
    if (value.is_array()) {
        return problem_in_array(value, schema, path, command);
    }
    return {};
}

} // namespace

std::string value_problem(
    const json::Value& value,
    const json::Value& schema,
    std::string_view name) {
    return problem_in(value, schema, {}, name);
}

std::string arguments_problem(std::string_view command, const json::Value& args) {
    // The help of `run` describes its file, which may be a bare array.
    const std::optional<json::Value> help = command_help(command == "run" ? "batch" : command);
    if (!help.has_value()) {
        return {};
    }
    const std::string problem = problem_in(args, member(*help, "args"), {}, command);
    if (!problem.empty() || (command != "run" && command != "batch")) {
        return problem;
    }
    static const json::Value kNoArguments(json::Value::Object{}, {});
    std::map<std::string, std::optional<json::Value>> helps;
    const json::Value::Array& commands = member(args, "commands").as_array();
    for (std::size_t index = 0U; index < commands.size(); ++index) {
        const std::string& name = member(commands[index], "op").as_string();
        const auto [found, inserted] = helps.try_emplace(name);
        if (inserted) {
            // The batch itself refuses the others, and says why.
            const editor::AgentOperationDescriptor* operation = find_operation(name);
            if (operation != nullptr && operation->category == "edit" && name != "batch") {
                found->second = command_help(name);
            }
        }
        if (!found->second.has_value()) {
            continue;
        }
        const json::Value* command_args = json::find_member(commands[index], "args");
        const std::string command_problem = problem_in(
            command_args != nullptr ? *command_args : kNoArguments,
            member(*found->second, "args"),
            {},
            name);
        if (!command_problem.empty()) {
            return "commands[" + std::to_string(index) + "]: " + command_problem;
        }
    }
    return {};
}

} // namespace marrow::cli
