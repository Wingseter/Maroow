#include "command_line.hpp"

#include <cstddef>
#include <iostream>
#include <iterator>
#include <system_error>
#include <utility>

namespace marrow::cli {

namespace json = marrow::runtime::json;

namespace {

bool parse_key_value(const std::string& argument, json::Value::Object* args, std::string* error_out) {
    const std::size_t separator = argument.find('=');
    if (separator == std::string::npos || separator == 0U) {
        *error_out = "Expected key=value, got '" + argument + "'.";
        return false;
    }
    std::string key = argument.substr(0U, separator);
    std::string text = argument.substr(separator + 1U);
    const json::LoadResult parsed = json::parse_document(text);
    json::Value value = parsed ? parsed.document->root : json::Value(std::move(text), {});
    if (!args->emplace(key, std::move(value)).second) {
        *error_out = "'" + key + "' is given twice.";
        return false;
    }
    return true;
}

bool parse_lock_wait(const std::string& text, std::optional<double>* seconds_out) {
    constexpr double kOneDay = 86400.0;
    const json::LoadResult parsed = json::parse_document(text);
    if (!parsed || !parsed.document->root.is_number() ||
        parsed.document->root.as_number() < 0.0 ||
        parsed.document->root.as_number() > kOneDay) {
        return false;
    }
    *seconds_out = parsed.document->root.as_number();
    return true;
}

} // namespace

bool parse_command_line(
    const std::vector<std::string>& arguments,
    CommandLine* command_line_out,
    std::string* error_out) {
    CommandLine line;
    line.command = arguments.front();
    std::optional<json::Value> whole_args;
    json::Value::Object keyed_args;

    for (std::size_t index = 1U; index < arguments.size(); ++index) {
        const std::string& argument = arguments[index];
        const std::string* next =
            index + 1U < arguments.size() ? &arguments[index + 1U] : nullptr;
        if (argument == "--dry-run") {
            line.dry_run = true;
        } else if (argument == "--lock-wait") {
            if (next == nullptr || !parse_lock_wait(*next, &line.lock_wait_seconds)) {
                *error_out = "--lock-wait needs a number of seconds from 0 to 86400.";
                return false;
            }
            ++index;
        } else if (argument == "--args") {
            if (whole_args.has_value()) {
                *error_out = "--args is given twice.";
                return false;
            }
            json::LoadResult parsed;
            if (next != nullptr && *next == "-") {
                // Arguments of any size fit through stdin.
                parsed = json::parse_document(
                    std::string(std::istreambuf_iterator<char>(std::cin), {}));
            } else if (next != nullptr) {
                parsed = json::parse_document(*next);
            }
            if (!parsed || !parsed.document->root.is_object()) {
                *error_out = "--args needs a JSON object, or - to read one from stdin" +
                    (parsed.error.has_value() ? ": " + parsed.error->message : std::string()) +
                    ".";
                return false;
            }
            whole_args = parsed.document->root;
            ++index;
        } else if (argument.rfind("--", 0U) == 0U) {
            *error_out = "Unknown option '" + argument + "'.";
            return false;
        } else if (line.project_path.empty()) {
            line.project_path = argument;
        } else if (line.command == "run") {
            if (!line.input.empty()) {
                *error_out = "run takes one file, or - for stdin; '" + argument + "' is extra.";
                return false;
            }
            line.input = argument;
        } else if (!parse_key_value(argument, &keyed_args, error_out)) {
            return false;
        }
    }

    // Leaving the project out makes the first key=value look like its path.
    std::error_code ignored;
    if (line.project_path.empty() ||
        (line.project_path.string().find('=') != std::string::npos &&
         !std::filesystem::exists(line.project_path, ignored))) {
        *error_out = "The project path is missing; it comes right after '" + line.command + "'.";
        return false;
    }
    if (line.command == "run" && line.input.empty()) {
        *error_out = "run needs a file, or - for stdin, after the project path.";
        return false;
    }
    if (whole_args.has_value() && (line.command == "run" || !keyed_args.empty())) {
        *error_out = line.command == "run"
            ? "run takes its commands from the file, not from --args."
            : "--args cannot be combined with key=value.";
        return false;
    }

    line.args = whole_args.has_value() ? std::move(*whole_args)
                                       : json::Value(std::move(keyed_args), {});
    *command_line_out = std::move(line);
    return true;
}

} // namespace marrow::cli
