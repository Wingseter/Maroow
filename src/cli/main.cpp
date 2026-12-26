#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "../editor/project_lock.hpp"
#include "argument_check.hpp"
#include "command_line.hpp"
#include "commands.hpp"
#include "marrow/editor/agent_control.hpp"
#include "marrow/editor/agent_dispatch.hpp"
#include "marrow/editor/session.hpp"
#include "marrow/runtime/json.hpp"
#include "render.hpp"

namespace {

using marrow::cli::CommandLine;
using marrow::editor::AgentCommandContext;
using marrow::editor::AgentCommandDispatcher;
using marrow::editor::AgentDispatchResult;
using marrow::editor::AgentOperationDescriptor;
namespace json = marrow::runtime::json;

enum ExitCode {
    kDone = 0,
    kFailed = 1,
    kWrongCommandLine = 2,
};

/// @return Whether stdout took the line, which a full disk or a closed pipe prevents.
bool print_line(const json::Value& value) {
    std::cout << json::serialize_compact(value) << '\n' << std::flush;
    return static_cast<bool>(std::cout);
}

ExitCode fail(
    ExitCode exit_code,
    std::string error_code,
    std::string message,
    std::string_view command = {}) {
    AgentDispatchResult result;
    result.message = std::move(message);
    result.error_code = std::move(error_code);
    result.op = std::string(command);
    if (const auto help = marrow::cli::command_help(command); help.has_value()) {
        result.category = json::find_member(*help, "category")->as_string();
        result.mutating = json::find_member(*help, "mutating")->as_boolean();
    }
    print_line(AgentCommandDispatcher::result_to_json(std::move(result)));
    return exit_code;
}

ExitCode unknown_operation(std::string_view name) {
    return fail(
        kWrongCommandLine,
        "unknown_operation",
        "Unknown operation '" + std::string(name) + "'. `marrow help` lists them.",
        name);
}

ExitCode help(const std::vector<std::string>& arguments) {
    if (arguments.size() == 1U) {
        std::cout << marrow::cli::overview_text() << std::flush;
        return std::cout ? kDone : kFailed;
    }
    if (arguments.size() > 2U) {
        return fail(kWrongCommandLine, "usage", "help takes at most one operation name.", "help");
    }
    const auto description = marrow::cli::command_help(arguments[1]);
    if (!description.has_value()) {
        return unknown_operation(arguments[1]);
    }
    return print_line(*description) ? kDone : kFailed;
}

bool is_edit(std::string_view command) {
    const AgentOperationDescriptor* operation = marrow::cli::find_operation(command);
    return command == "run" || (operation != nullptr && operation->category == "edit");
}

bool is_import(std::string_view command) {
    return command.rfind("import.", 0U) == 0U || command == "atlas.pack";
}

bool can_write(const CommandLine& line) {
    return !line.dry_run &&
        (is_edit(line.command) || line.command == "save" || line.command == "export_runtime");
}

/// Checks the options against the command, which the grammar alone cannot do.
std::string misused_option(const CommandLine& line) {
    if (line.dry_run && !is_edit(line.command) && !is_import(line.command)) {
        return line.command + " does not take --dry-run.";
    }
    if (line.lock_wait_seconds.has_value() && !can_write(line)) {
        return "--lock-wait is only for commands that write the project.";
    }
    return {};
}

/// Reads the commands of `run` into `line->args`, as the arguments of a batch.
std::string read_run_input(CommandLine* line) {
    const std::string name = line->input == "-" ? "stdin" : line->input;
    std::ifstream file;
    if (line->input != "-") {
        std::error_code error;
        file.open(line->input, std::ios::binary);
        if (!file || std::filesystem::is_directory(line->input, error)) {
            return "run cannot read '" + name + "'.";
        }
    }
    std::istream& input = line->input == "-" ? std::cin : file;
    const std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    if (input.bad()) {
        return "run cannot read '" + name + "'.";
    }
    json::LoadResult parsed = json::parse_document(text);
    if (!parsed) {
        const json::LoadError& error = *parsed.error;
        return name + ":" + std::to_string(error.location.line) + ":" +
            std::to_string(error.location.column) + ": " + error.message + ".";
    }
    json::Value& root = parsed.document->root;
    if (root.is_array()) {
        line->args = json::Value(json::Value::Object{{"commands", std::move(root)}}, {});
        return {};
    }
    if (!root.is_object()) {
        return name + " must hold an array of commands, or an object with commands and label.";
    }
    for (const auto& [member, unused] : root.as_object()) {
        if (member != "commands" && member != "label") {
            return name + " may hold only commands and label, not '" + member + "'." +
                (member == "dry_run" ? " Use --dry-run." : "");
        }
    }
    line->args = std::move(root);
    return {};
}

/// The project file itself. Saving through a link would replace the link, and a lock beside
/// a link would not keep out somebody who names the file.
std::filesystem::path real_project_path(
    const std::filesystem::path& path,
    std::error_code* error_out) {
    const std::filesystem::path real = std::filesystem::canonical(path, *error_out);
    if (*error_out) {
        return {};
    }
    // The directory stays as it was typed where that is possible, because the paths among
    // the arguments are compared with it as text.
    const std::filesystem::path directory =
        std::filesystem::absolute(path).lexically_normal().parent_path();
    std::error_code ignored;
    return std::filesystem::equivalent(directory, real.parent_path(), ignored)
        ? directory / real.filename()
        : real;
}

AgentDispatchResult dispatch(
    AgentCommandContext& context,
    std::string_view operation,
    json::Value::Object args) {
    return AgentCommandDispatcher::dispatch(
        context,
        json::Value(
            json::Value::Object{
                {"op", json::Value(std::string(operation), {})},
                {"args", json::Value(std::move(args), {})}},
            {}));
}

/// Prints the result of a command that is over. Losing the output fails only a command whose
/// whole effect it was: after a write, exit code 1 would say that the file is unchanged.
ExitCode finish(AgentDispatchResult result, bool writes) {
    const bool ok = result.ok;
    const bool printed = print_line(AgentCommandDispatcher::result_to_json(std::move(result)));
    return ok && (printed || writes) ? kDone : kFailed;
}

/// Applies the commands as one batch and saves the project if they changed it.
ExitCode run_edits(const CommandLine& line, AgentCommandContext& context) {
    json::Value::Object batch;
    if (line.command == "run" || line.command == "batch") {
        batch = line.args.as_object();
    } else {
        json::Value command(
            json::Value::Object{{"op", json::Value(line.command, {})}, {"args", line.args}}, {});
        batch.emplace("commands", json::Value(json::Value::Array{std::move(command)}, {}));
    }
    batch.emplace("dry_run", json::Value(line.dry_run, {}));
    AgentDispatchResult result = dispatch(context, "batch", std::move(batch));
    if (!result.ok || line.dry_run) {
        return finish(std::move(result), false);
    }

    const auto changed = [&](std::string_view what) {
        return json::find_member(result.scene_delta, what)->as_boolean();
    };
    json::Value saved;
    if (changed("project_changed")) {
        AgentDispatchResult save = dispatch(context, "save", {});
        if (!save.ok) {
            return finish(std::move(save), false);
        }
        saved = std::move(save.scene_delta);
    } else if (changed("preview_changed")) {
        return fail(
            kFailed,
            "no_persistent_change",
            "Nothing was saved: only preview state changed, and that does not outlive the command.",
            line.command);
    }
    json::Value answer = AgentCommandDispatcher::result_to_json(std::move(result));
    answer.as_object().emplace("saved", std::move(saved));
    print_line(answer);
    return kDone;
}

ExitCode run_command(const CommandLine& line) {
    const std::string& command = line.command;
    if (command == "undo" || command == "redo" || command == "agent.pause" ||
        command == "agent.resume" || command == "agent.terminate") {
        return fail(
            kFailed,
            "needs_running_editor",
            command + " needs a session that outlives the command, such as a running editor.",
            command);
    }

    std::error_code error;
    const std::filesystem::path project_path = real_project_path(line.project_path, &error);
    if (error || !std::filesystem::is_regular_file(project_path, error)) {
        return fail(
            kFailed,
            "project_open_failed",
            line.project_path.string() + ": " + (error ? error.message() : "Not a file") + ".",
            command);
    }
    marrow::editor::detail::ProjectLockResult lock;
    if (can_write(line)) {
        const double seconds = line.lock_wait_seconds.value_or(30.0);
        lock = marrow::editor::detail::lock_project(
            project_path,
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::duration<double>(seconds)));
        if (!lock.error.empty()) {
            return fail(
                kFailed, "lock_failed", lock.error + ". Nothing was done.", command);
        }
        if (!lock.lock) {
            return fail(
                kFailed,
                "project_busy",
                "Another marrow command is still writing this project. Nothing was done. It holds " +
                    lock.path.string() + ".",
                command);
        }
    }
    marrow::editor::EditorSession session;
    const auto opened = session.open(project_path);
    if (!opened) {
        return fail(
            kFailed,
            "project_open_failed",
            opened.error.has_value() ? opened.error->format() : "The project did not load.",
            command);
    }

    marrow::editor::AgentControlState control;
    AgentCommandContext context{
        session, control, marrow::editor::AgentWritePolicy::DirectInProject};
    if (is_edit(command)) {
        return run_edits(line, context);
    }
    if (command == "render") {
        return finish(marrow::cli::render(session, line.args), false);
    }
    json::Value::Object args = line.args.as_object();
    if (is_import(command)) {
        args.emplace("dry_run", json::Value(line.dry_run, {}));
    }
    AgentDispatchResult result = dispatch(context, command, std::move(args));
    if (!result.review.is_null()) {
        if (command != "import.psd_layers") {
            // The editor does not run these either: its button only acknowledges them.
            std::string message =
                command + " only checks its arguments, with --dry-run; nothing was written.";
            if (command != "atlas.pack") {
                message += " `spine_to_marrow <in> <out>` does the import.";
            }
            return fail(kFailed, "unsupported", std::move(message), command);
        }
        result.ok = false;
        result.error_code = "review_required";
        result.message = command + " needs approval in a running editor; nothing was written.";
    }
    return finish(std::move(result), can_write(line));
}

ExitCode run(const std::vector<std::string>& arguments) {
    if (arguments.empty()) {
        return fail(
            kWrongCommandLine, "usage", "No command given. `marrow help` explains the commands.");
    }
    const std::string& command = arguments.front();
    if (command == "help") {
        return help(arguments);
    }
    if (!marrow::cli::command_help(command).has_value()) {
        return unknown_operation(command);
    }

    CommandLine line;
    std::string error;
    if (marrow::cli::parse_command_line(arguments, &line, &error)) {
        error = misused_option(line);
    }
    if (error.empty() && command == "run") {
        error = read_run_input(&line);
    }
    if (error.empty()) {
        error = marrow::cli::arguments_problem(command, line.args);
    }
    if (!error.empty()) {
        return fail(
            kWrongCommandLine,
            "usage",
            error + " `marrow help` shows the grammar.",
            command);
    }
    return run_command(line);
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(std::vector<std::string>(argv + (argc > 0 ? 1 : 0), argv + argc));
    } catch (const std::exception& error) {
        return fail(kFailed, "internal_error", error.what());
    }
}
