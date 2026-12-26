#include <algorithm>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

#include "../editor/agent_dispatch_internal.hpp"
#include "../editor/project_backup.hpp"
#include "../editor/project_live.hpp"
#include "../editor/project_lock.hpp"
#include "argument_check.hpp"
#include "command_line.hpp"
#include "commands.hpp"
#include "marrow/editor/agent_control.hpp"
#include "marrow/editor/agent_dispatch.hpp"
#include "marrow/editor/project.hpp"
#include "marrow/editor/session.hpp"
#include "marrow/runtime/json.hpp"
#include "mcp.hpp"
#include "render.hpp"
#include "undo_store.hpp"

namespace {

using marrow::cli::CommandLine;
using marrow::editor::AgentCommandContext;
using marrow::editor::AgentCommandDispatcher;
using marrow::editor::AgentDispatchResult;
using marrow::editor::AgentOperationDescriptor;
namespace json = marrow::runtime::json;
namespace live = marrow::editor::live;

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

AgentDispatchResult result_of(std::string_view command, std::string message) {
    AgentDispatchResult result;
    result.message = std::move(message);
    result.op = std::string(command);
    if (const auto help = marrow::cli::command_help(command); help.has_value()) {
        result.category = json::find_member(*help, "category")->as_string();
        result.mutating = json::find_member(*help, "mutating")->as_boolean();
    }
    return result;
}

ExitCode fail(
    ExitCode exit_code,
    std::string error_code,
    std::string message,
    std::string_view command = {}) {
    AgentDispatchResult result = result_of(command, std::move(message));
    result.error_code = std::move(error_code);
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
    if (const std::string_view reason = marrow::cli::reason_unsupported(arguments[1]);
        !reason.empty()) {
        return fail(kFailed, "unsupported", std::string(reason), arguments[1]);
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

/// Where the editor can show an edit: at its first key, or else in its first animation.
json::Value focus_of(const json::Value& changes) {
    const auto first_left = [&](std::string_view list) -> const json::Value* {
        for (const json::Value& entry : json::find_member(changes, list)->as_array()) {
            if (!json::find_member(entry, "after")->is_null()) {
                return &entry;
            }
        }
        return nullptr;
    };
    json::Value::Object focus;
    if (const json::Value* key = first_left("keys"); key != nullptr) {
        focus.emplace("animation", *json::find_member(*key, "animation"));
        focus.emplace("time", *json::find_member(*key, "time"));
    } else if (const json::Value* animation = first_left("animations"); animation != nullptr) {
        focus.emplace("animation", *json::find_member(*animation, "name"));
    } else {
        return {};
    }
    return json::Value(std::move(focus), {});
}

/// The attempt changed nothing and a new one may succeed.
enum class StartOver {
    ProjectChanged,
    EditorClosed,
};

using Outcome = std::variant<ExitCode, StartOver>;

/// One attempt at a command: on what a running editor holds, or else on the project file.
class Attempt {
public:
    Attempt(
        const CommandLine& line,
        const std::filesystem::path& project_path,
        std::chrono::milliseconds wait)
        : line_(line),
          project_path_(project_path),
          // An editor needs a moment to answer even a caller who does not want to wait.
          wait_(std::max(wait, std::chrono::milliseconds(2000))),
          client_(live::Client::connect(project_path)) {}

    Outcome run() {
        if (const std::optional<Outcome> over = load(); over.has_value()) {
            return *over;
        }
        const std::string& command = line_.command;
        if (command == "undo") {
            return undo();
        }
        if (is_edit(command)) {
            return edit();
        }
        if (command == "save" && client_.live() && names_the_project()) {
            return save_in_editor();
        }
        if (command == "render") {
            return finish(marrow::cli::render(session_, line_.args), false);
        }
        return run_operation();
    }

private:
    ExitCode fail(std::string error_code, std::string message) {
        return ::fail(kFailed, std::move(error_code), std::move(message), line_.command);
    }

    /// Prints the result of a command that is over. Losing the output fails only a command
    /// whose whole effect it was: after a write, exit code 1 would say that nothing changed.
    ExitCode finish(json::Value answer, bool writes) {
        const bool ok = json::find_member(answer, "ok")->as_boolean();
        if (ok && editor_unsaved_.has_value()) {
            answer.as_object().emplace(
                "editor",
                json::Value(
                    json::Value::Object{{"unsaved", json::Value(*editor_unsaved_, {})}}, {}));
        }
        const bool printed = print_line(answer);
        return ok && (printed || writes) ? kDone : kFailed;
    }

    ExitCode finish(AgentDispatchResult result, bool writes) {
        return finish(AgentCommandDispatcher::result_to_json(std::move(result)), writes);
    }

    ExitCode describe_editor(json::Value::Object editor) {
        const bool open = !editor.empty();
        editor.emplace("open", json::Value(open, {}));
        AgentDispatchResult result = result_of(
            line_.command,
            open ? "An editor has the project open." : "No editor has the project open.");
        result.ok = true;
        result.scene_delta = json::Value(std::move(editor), {});
        return finish(std::move(result), false);
    }

    /// Opens the project. Has an outcome when the command ends here.
    std::optional<Outcome> load() {
        const bool describes_editor = line_.command == "editor.describe";
        marrow::editor::ProjectLoadResult opened;
        if (client_.live()) {
            live::Reply snapshot = client_.request("snapshot", {}, wait_);
            if (const auto over = not_done(snapshot); over.has_value()) {
                return over;
            }
            json::Value::Object& answer = snapshot.answer.as_object();
            json::Value::Object& editor = answer.at("editor").as_object();
            if (describes_editor) {
                return describe_editor(std::move(editor));
            }
            if (can_write(line_) && editor.at("agents_blocked").as_boolean()) {
                return fail(
                    "agents_blocked",
                    "Agents are blocked in the editor. Nothing was done; reading still works.");
            }
            editor_unsaved_ = editor.at("unsaved").as_boolean();
            base_ = answer.at("base").as_string();
            opened = session_.open_text(project_path_, std::move(answer.at("text").as_string()));
            if (opened && *editor_unsaved_) {
                // Or the session takes the editor's text for the content of the file, and
                // reports no unsaved changes.
                session_.note_project_file_text(
                    marrow::editor::detail::read_file_bytes(project_path_).value_or(""));
            }
        } else if (!client_.error().empty()) {
            return editor_out_of_reach();
        } else if (describes_editor) {
            return describe_editor({});
        } else {
            opened = session_.open(project_path_);
        }
        if (!opened) {
            return fail(
                "project_open_failed",
                opened.error.has_value() ? opened.error->format() : "The project did not load.");
        }
        return std::nullopt;
    }

    ExitCode editor_out_of_reach() {
        return fail(
            "lock_failed",
            "An editor has the project open, and marrow cannot write to it: " + client_.error() +
                ". Nothing was done.");
    }

    ExitCode editor_closed() {
        return fail(
            "editor_closed",
            "The editor did not say what became of the request. It closed, or it cannot write "
            "its answer. Read the project again, and repeat the command if it had no effect.");
    }

    /// How the command goes on when the editor did not do what it was asked. Has no value
    /// when it did.
    std::optional<Outcome> not_done(const live::Reply& reply) {
        if (reply.status == live::Status::Busy) {
            return fail(
                "editor_busy",
                "The editor did not take the request in time: somebody is in the middle of a "
                "drag, of typing a value or of a dialog. Nothing was done. Try again, or wait "
                "longer with --lock-wait.");
        }
        if (reply.status == live::Status::EditorGone) {
            if (!client_.error().empty()) {
                return editor_out_of_reach();
            }
            return StartOver::EditorClosed;
        }
        const json::Value::Object& answer = reply.answer.as_object();
        if (answer.at("ok").as_boolean()) {
            return std::nullopt;
        }
        const std::string& code = answer.at("code").as_string();
        if (code == "conflict") {
            return StartOver::ProjectChanged;
        }
        return fail(code, answer.at("message").as_string());
    }

    AgentDispatchResult dispatch(std::string_view operation, json::Value::Object args) {
        return ::dispatch(context_, operation, std::move(args));
    }

    std::string project_text() const {
        return marrow::editor::serialize_project(*session_.project());
    }

    /// Identifies the project for `undo`: see undo_store.hpp.
    std::string undo_token() const {
        const marrow::editor::ProjectData& project = *session_.project();
        return live::token(marrow::editor::serialize_project(
            marrow::editor::rebase_project_paths(project, project.source_path)));
    }

    /// Applies the commands as one batch and saves the project if they changed it.
    Outcome edit() {
        const std::string& command = line_.command;
        const std::string start = project_text();
        const std::string start_token = undo_token();
        json::Value::Object batch;
        if (command == "run" || command == "batch") {
            batch = line_.args.as_object();
        } else {
            json::Value single(
                json::Value::Object{{"op", json::Value(command, {})}, {"args", line_.args}}, {});
            batch.emplace("commands", json::Value(json::Value::Array{std::move(single)}, {}));
            batch.emplace("label", json::Value("Agent: " + command, {}));
        }
        batch.emplace("dry_run", json::Value(line_.dry_run, {}));
        AgentDispatchResult result = dispatch("batch", std::move(batch));
        if (!result.ok || line_.dry_run) {
            return finish(std::move(result), false);
        }

        const auto changed = [&](std::string_view what) {
            return json::find_member(result.scene_delta, what)->as_boolean();
        };
        json::Value saved;
        if (changed("project_changed")) {
            if (const auto over = hand_over(&result, &saved); over.has_value()) {
                return *over;
            }
            marrow::cli::keep_for_undo(project_path_, start, start_token, undo_token());
        } else if (changed("preview_changed")) {
            return fail(
                "no_persistent_change",
                "Nothing was saved: only preview state changed, and that does not outlive the "
                "command.");
        }
        return finish_edit(std::move(result), std::move(saved));
    }

    /// Takes back the last edit that marrow made, if nothing happened to the project since.
    Outcome undo() {
        namespace detail = marrow::editor::agent_detail;
        const std::optional<marrow::cli::UndoEntry> entry =
            marrow::cli::newest_undo_entry(project_path_);
        if (!entry.has_value()) {
            return fail(
                "nothing_to_undo", "marrow keeps no edit of this project to take back.");
        }
        if (entry->token != undo_token()) {
            return fail(
                "nothing_to_undo",
                "The project is not as the last marrow edit left it, so nothing is taken back. "
                "Somebody changed it since: a person in the editor, or another program.");
        }
        const auto keys = [&] {
            return detail::all_timeline_keys(*session_.runtime_data(), *session_.project());
        };
        const json::Value::Array before = keys();
        const auto adopted = session_.adopt_project_text(
            marrow::editor::detail::read_file_bytes(entry->path).value_or(""),
            {marrow::editor::EditKind::Generic, "Agent: undo"},
            false);
        if (!adopted) {
            return fail(
                "project_open_failed",
                "The version kept for undo cannot be put back: " + adopted.error->format());
        }
        AgentDispatchResult result = result_of(
            line_.command,
            line_.dry_run ? "Would take back the last marrow edit; nothing was written."
                          : "Took back the last marrow edit.");
        result.ok = true;
        result.scene_delta = json::Value(
            json::Value::Object{
                {"dry_run", json::Value(line_.dry_run, {})},
                {"project_changed", json::Value(adopted.changed, {})},
                {"changes", detail::timeline_changes_value(before, keys())}},
            {});
        if (line_.dry_run) {
            return finish(std::move(result), false);
        }
        json::Value saved;
        if (const auto over = hand_over(&result, &saved); over.has_value()) {
            return *over;
        }
        std::error_code ignored;
        std::filesystem::remove(entry->path, ignored);
        return finish_edit(std::move(result), std::move(saved));
    }

    ExitCode finish_edit(AgentDispatchResult result, json::Value saved) {
        json::Value answer = AgentCommandDispatcher::result_to_json(std::move(result));
        answer.as_object().emplace("saved", std::move(saved));
        return finish(std::move(answer), true);
    }

    /// Gives the edited project to the editor, or else to the file. Has an outcome when the
    /// edit did not take effect.
    std::optional<Outcome> hand_over(AgentDispatchResult* result, json::Value* saved_out) {
        if (client_.live()) {
            return commit(result, saved_out);
        }
        AgentDispatchResult save = dispatch("save", {});
        if (!save.ok) {
            return finish(std::move(save), false);
        }
        *saved_out = std::move(save.scene_delta);
        return std::nullopt;
    }

    std::optional<Outcome> commit(AgentDispatchResult* result, json::Value* saved_out) {
        const std::string text = project_text();
        live::Reply reply = client_.request(
            "commit",
            {{"base", json::Value(base_, {})},
             {"text", json::Value(text, {})},
             {"label", json::Value(std::string(session_.undo_label()), {})},
             {"op", json::Value(line_.command, {})},
             {"focus", focus_of(*json::find_member(result->scene_delta, "changes"))}},
            wait_);
        if (reply.status == live::Status::EditorGone && reply.claimed) {
            if (marrow::editor::detail::read_file_bytes(project_path_) != text) {
                return editor_closed();
            }
            result->message += " The editor saved the edit, but could not confirm it.";
            editor_unsaved_ = false;
            *saved_out = json::Value(
                json::Value::Object{
                    {"path", json::Value(project_path_.string(), {})}, {"backup", json::Value()}},
                {});
            return std::nullopt;
        }
        if (const auto over = not_done(reply); over.has_value()) {
            return over;
        }
        json::Value::Object& answer = reply.answer.as_object();
        editor_unsaved_ = answer.at("editor").as_object().at("unsaved").as_boolean();
        if (*editor_unsaved_) {
            result->message += " The editor holds unsaved changes, so the file was not written.";
        }
        *saved_out = std::move(answer.at("saved"));
        return std::nullopt;
    }

    /// Whether `save` is to write the project file itself and not a copy.
    bool names_the_project() const {
        const json::Value* path = json::find_member(line_.args, "path");
        std::error_code ignored;
        return path == nullptr ||
            std::filesystem::equivalent(path->as_string(), project_path_, ignored);
    }

    Outcome save_in_editor() {
        live::Reply reply = client_.request("save", {}, wait_);
        if (reply.status == live::Status::EditorGone && reply.claimed) {
            return editor_closed();
        }
        if (const auto over = not_done(reply); over.has_value()) {
            return *over;
        }
        AgentDispatchResult result = result_of(line_.command, "Project saved.");
        result.ok = true;
        result.scene_delta = std::move(reply.answer.as_object().at("saved"));
        editor_unsaved_ = false;
        return finish(std::move(result), true);
    }

    ExitCode run_operation() {
        const std::string& command = line_.command;
        json::Value::Object args = line_.args.as_object();
        if (is_import(command)) {
            args.emplace("dry_run", json::Value(line_.dry_run, {}));
        }
        AgentDispatchResult result = dispatch(command, std::move(args));
        if (!result.review.is_null()) {
            if (command != "import.psd_layers") {
                // The editor does not run these either: its button only acknowledges them.
                std::string message =
                    command + " only checks its arguments, with --dry-run; nothing was written.";
                if (command != "atlas.pack") {
                    message += " `spine_to_marrow <in> <out>` does the import.";
                }
                return fail("unsupported", std::move(message));
            }
            result.ok = false;
            result.error_code = "review_required";
            result.message = command + " needs approval in a running editor; nothing was written.";
        }
        return finish(std::move(result), can_write(line_));
    }

    const CommandLine& line_;
    const std::filesystem::path& project_path_;
    std::chrono::milliseconds wait_;
    live::Client client_;
    /// Says which project the editor had when it gave out the text.
    std::string base_;
    /// Only with an editor.
    std::optional<bool> editor_unsaved_;
    marrow::editor::EditorSession session_;
    marrow::editor::AgentControlState control_;
    AgentCommandContext context_{
        session_, control_, marrow::editor::AgentWritePolicy::DirectInProject};
};

ExitCode run_command(const CommandLine& line) {
    const std::string& command = line.command;
    if (const std::string_view reason = marrow::cli::reason_unsupported(command);
        !reason.empty()) {
        return fail(kFailed, "unsupported", std::string(reason), command);
    }

    std::error_code error;
    const std::filesystem::path project_path =
        live::real_project_path(line.project_path, &error);
    if (error || !std::filesystem::is_regular_file(project_path, error)) {
        return fail(
            kFailed,
            "project_open_failed",
            line.project_path.string() + ": " + (error ? error.message() : "Not a file") + ".",
            command);
    }
    const auto wait = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::duration<double>(line.lock_wait_seconds.value_or(30.0)));
    marrow::editor::detail::ProjectLockResult lock;
    if (can_write(line)) {
        lock = marrow::editor::detail::lock_project(project_path, wait);
        if (!lock.error.empty()) {
            return fail(
                kFailed, "lock_failed", lock.error + ". Nothing was done.", command);
        }
        if (!lock.lock) {
            return fail(
                kFailed,
                "project_busy",
                "Another marrow command is still writing this project. Nothing was done. "
                "It holds " + lock.path.string() + ".",
                command);
        }
    }

    StartOver reason{};
    for (int attempt = 0; attempt < 3; ++attempt) {
        const Outcome outcome = Attempt(line, project_path, wait).run();
        if (const ExitCode* exit_code = std::get_if<ExitCode>(&outcome); exit_code != nullptr) {
            return *exit_code;
        }
        reason = std::get<StartOver>(outcome);
    }
    if (reason == StartOver::ProjectChanged) {
        return fail(
            kFailed,
            "project_changed_in_editor",
            "The project changed in the editor during each of three attempts. Nothing was done; "
            "try again. A shorter `run` meets a change less often.",
            command);
    }
    return fail(
        kFailed,
        "editor_closed",
        "An editor closed during each of three attempts. Nothing was done; try again.",
        command);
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
    if (command == "mcp") {
        return static_cast<ExitCode>(marrow::cli::run_mcp_server(arguments));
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
