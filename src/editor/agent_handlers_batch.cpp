#include "agent_dispatch_internal.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace marrow::editor::agent_detail {

namespace {

constexpr std::size_t kMaxBatchCommands = 2000;
constexpr std::size_t kMaxCommandsWithResults = 20;

/// @brief Undoes the group when the batch leaves without ending it.
class EditGroupGuard {
public:
    explicit EditGroupGuard(EditorSession& session) : session_(session) {}
    ~EditGroupGuard() {
        if (session_.edit_group_active()) {
            try {
                session_.end_edit_group(false);
            } catch (...) {
            }
        }
    }
    EditGroupGuard(const EditGroupGuard&) = delete;
    EditGroupGuard& operator=(const EditGroupGuard&) = delete;

private:
    EditorSession& session_;
};

std::string command_problem(const json::Value& command) {
    const json::Value* op = json::find_member(command, "op");
    if (!command.is_object() || op == nullptr || !op->is_string()) {
        return "a command is an object with a string op.";
    }
    const std::string& name = op->as_string();
    const OperationSpec* spec = find_operation(name);
    if (spec == nullptr) {
        return "unknown operation: " + name + ".";
    }
    if (spec->category != "edit" || name == "batch" || name == "undo" || name == "redo") {
        return name + " cannot run in a batch; only edit operations other than batch, undo "
            "and redo can.";
    }
    const json::Value* args = json::find_member(command, "args");
    if (args != nullptr && !args->is_object()) {
        return "args must be an object.";
    }
    if (bool_arg(args, "dry_run")) {
        return "dry_run is an argument of the batch, not of its commands.";
    }
    return {};
}

/// @brief Why the batch is refused before any of it runs. Empty when it is not.
std::string batch_problem(const json::Value* args) {
    const json::Value* commands =
        args != nullptr ? json::find_member(*args, "commands") : nullptr;
    if (commands == nullptr || !commands->is_array()) {
        return "batch requires commands, an array of {\"op\", \"args\"} objects.";
    }
    const std::size_t count = commands->as_array().size();
    if (count == 0U || count > kMaxBatchCommands) {
        return "batch takes 1 to " + std::to_string(kMaxBatchCommands) + " commands, not " +
            std::to_string(count) + ".";
    }
    if (const json::Value* dry_run = json::find_member(*args, "dry_run");
        dry_run != nullptr && !dry_run->is_boolean()) {
        return "batch dry_run must be a boolean.";
    }
    if (const json::Value* label = json::find_member(*args, "label");
        label != nullptr && !label->is_string()) {
        return "batch label must be a string.";
    }
    for (std::size_t index = 0U; index < count; ++index) {
        if (const std::string problem = command_problem(commands->as_array()[index]);
            !problem.empty()) {
            return "commands[" + std::to_string(index) + "]: " + problem;
        }
    }
    return {};
}

std::string counted_commands(std::size_t count) {
    return std::to_string(count) + (count == 1U ? " command" : " commands");
}

} // namespace

AgentDispatchResult handle_batch_operation(
    AgentCommandContext& context,
    const json::Value& cmd,
    const OperationSpec& operation) {
    const json::Value* args = command_args(cmd);
    if (const std::string problem = batch_problem(args); !problem.empty()) {
        return make_error(problem, operation.name, &operation);
    }
    const json::Value::Array& commands = json::find_member(*args, "commands")->as_array();
    const std::size_t count = commands.size();
    const bool dry_run = bool_arg(args, "dry_run");
    EditorSession& session = context.session;

    const json::Value::Array keys_before =
        all_timeline_keys(*session.runtime_data(), *session.project());
    if (const SessionResult begun = session.begin_edit_group(); !begun) {
        return make_error(
            begun.error->format(), operation.name, &operation, "transaction_active");
    }
    const EditGroupGuard guard(session);

    json::Value::Array unchanged;
    json::Value::Array results;
    for (std::size_t index = 0U; index < count; ++index) {
        AgentDispatchResult result = run_command(context, commands[index]);
        if (result.ok) {
            if (result.scene_delta.is_object()) {
                // The commands are never told of a dry run of the batch, so theirs is false.
                result.scene_delta.as_object().erase("dry_run");
                if (result.scene_delta.as_object().empty()) {
                    result.scene_delta = json::Value();
                }
            }
            if (!result.scene_delta.is_null() && count <= kMaxCommandsWithResults) {
                results.push_back(object_value(
                    {{"index", number_value(index)},
                     {"op", string_value(result.op)},
                     {"scene_delta", std::move(result.scene_delta)}}));
            }
            continue;
        }
        if (result.error_code == "no_change") {
            unchanged.push_back(number_value(index));
            continue;
        }

        std::string message = "Command " + std::to_string(index) + " (" + result.op +
            ") failed: " + result.message;
        if (!result.message.empty() && result.message.back() != '.') {
            message += '.';
        }
        if (const EditGroupResult undone = session.end_edit_group(false); !undone) {
            message += " Undoing the commands before it failed too: " + undone.error->format();
            result.error_code = "rollback_failed";
        } else {
            message += " Nothing was applied.";
        }
        return make_error_with_delta(
            std::move(message),
            operation.name,
            &operation,
            object_value(
                {{"failed_index", number_value(index)},
                 {"failed_op", string_value(result.op)},
                 {"count", number_value(count)}}),
            result.error_code);
    }

    json::Value changes = timeline_changes_value(
        keys_before, all_timeline_keys(*session.runtime_data(), *session.project()));
    std::string label = "Agent batch (" + std::to_string(count) +
        (count == 1U ? " edit)" : " edits)");
    if (const auto requested = string_arg(*args, "label"); requested.has_value()) {
        label = std::string(*requested);
    }
    const EditGroupResult ended = session.end_edit_group(!dry_run, std::move(label));
    if (!ended) {
        return make_error(
            "Ending the batch failed: " + ended.error->format(),
            operation.name,
            &operation,
            "rollback_failed");
    }

    std::string message = "Applied " + counted_commands(count) + ".";
    if (dry_run) {
        message = "Validated " + counted_commands(count) + "; nothing was applied.";
    } else if (!unchanged.empty()) {
        message = "Applied " + std::to_string(count - unchanged.size()) + " of " +
            counted_commands(count) + "; " + std::to_string(unchanged.size()) +
            " changed nothing.";
    }
    json::Value::Object report{
        {"dry_run", bool_value(dry_run)},
        {"count", number_value(count)},
        {"unchanged", array_value(std::move(unchanged))},
        {"project_changed", bool_value(ended.project_changed)},
        {"preview_changed", bool_value(ended.preview_changed)},
        {"changes", std::move(changes)}};
    if (count <= kMaxCommandsWithResults) {
        report.emplace("results", array_value(std::move(results)));
    }
    return make_success(
        std::move(message), operation.name, &operation, object_value(std::move(report)));
}

} // namespace marrow::editor::agent_detail
