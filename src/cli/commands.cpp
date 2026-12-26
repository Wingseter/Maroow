#include "commands.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

namespace marrow::cli {

namespace json = marrow::runtime::json;

namespace {

constexpr std::string_view kIntroduction = R"(marrow reads and edits a Marrow project without opening a window.

  marrow help [<operation> | run | undo | render | editor.describe]
  marrow <operation> <project.marrow> [key=value ...] [--args '<json object>'] [--dry-run] [--lock-wait <seconds>]
  marrow run <project.marrow> <file | -> [--dry-run] [--lock-wait <seconds>]
  marrow undo <project.marrow> [--dry-run] [--lock-wait <seconds>]
  marrow render <project.marrow> [key=value ...] [--lock-wait <seconds>]
  marrow editor.describe <project.marrow> [--lock-wait <seconds>]
  marrow mcp [<project.marrow>]

Arguments: a value is read as JSON, and as plain text when it is not JSON:
  bone=spine  time=0.25  'slots=["a","b"]'  attachment=null
  Text that is also JSON, such as a bone named 12, goes through --args '{"bone":"12"}'.
  --args - reads the JSON object from standard input.
  marrow help <operation> prints the arguments an operation takes, as a JSON Schema.

Output: one line of JSON. "ok" says whether it worked, "scene_delta" is the result and
  "error.code" is the reason when it did not work.
Exit code: 0 done; 1 refused or failed, and neither the project file nor the project in
  the editor was changed (only "editor_closed" cannot tell); 2 the command line is wrong
  and nothing was run.

Saving: an edit saves the project by itself, and "saved" names the file and a backup of what
  it held before, of which the newest 20 stay; "saved":null means that nothing was written.
  With --dry-run it reports what would change and writes nothing.
Taking back: marrow undo <project> takes back the last marrow edit, and the one before
  it when called again, as long as nobody else changed the project in between. It may be
  another agent's: --dry-run shows what would be taken back.
With the editor open: marrow works on what the editor holds, unsaved changes included,
  and an edit appears there at once as one undo step. "editor" is then in the result. If
  "editor.unsaved" is true the edit is in the editor and not in the file: the person
  saves. The person can change your edits or take them back, and nothing tells you: read
  the project again before you rely on them. marrow editor.describe <project> tells what
  the person looks at.
Waiting: up to 30 seconds for another marrow edit of the same project and for a busy
  editor; --lock-wait changes that.
For an MCP client: marrow mcp serves these commands as four tools over standard input and
  output. There --dry-run is the argument dry_run, --lock-wait is lock_wait, the key=value
  arguments are the members of args, and marrow run is the operation batch.
)";

struct CliCommand {
    std::string_view name;
    std::string_view category;
    bool mutating;
    std::string_view description;
    std::string_view args_schema_json;
};

constexpr std::array<CliCommand, 4> kCliCommands{{
    {"run",
     "edit",
     true,
     "Apply a list of edit commands from a JSON file, or from stdin when the file is -, and "
     "save once. Either every command is applied or none is. The schema describes the file.",
     R"json({"oneOf":[
         {"type":"array","minItems":1,"maxItems":2000,"items":{
             "type":"object",
             "properties":{"op":{"type":"string"},"args":{"type":"object"}},
             "required":["op"]}},
         {"type":"object",
          "properties":{
             "commands":{"type":"array","minItems":1,"maxItems":2000,"items":{
                 "type":"object",
                 "properties":{"op":{"type":"string"},"args":{"type":"object"}},
                 "required":["op"]}},
             "label":{"type":"string"}},
          "required":["commands"]}]})json"},
    {"undo",
     "edit",
     true,
     "Take back the last marrow edit of the project, whoever sent it: \"changes\" lists what was "
     "taken back, and --dry-run shows it before. Works only while the project is exactly as that "
     "edit left it, so it never takes back what a person did; up to 20 edits in a row.",
     R"json({"type":"object","properties":{}})json"},
    {"render",
     "inspection",
     false,
     "Draw the setup pose, or an animation at given times, to one PNG per pose. The frame it "
     "used is in the result; pass it back to compare two renders.",
     R"json({"type":"object","properties":{
         "animation":{"type":"string","description":"Omit for the setup pose."},
         "times":{"type":"array","items":{"type":"number","minimum":0},"minItems":1,"maxItems":64,
             "description":"Seconds. Default: 0, 1/4, 1/2 and 3/4 of the duration."},
         "size":{"type":"integer","minimum":64,"maximum":2048,"default":512},
         "skins":{"type":"array","items":{"type":"string"},
             "description":"Default: the preview skins of the project."},
         "background":{"type":"string","default":"#808890"},
         "bones":{"type":"boolean","default":false,"description":"Draw the bones on top."},
         "sheet":{"type":"boolean","default":false,"description":"Also write one image with all poses side by side, in reading order. It may be up to 4096 pixels wide."},
         "frame":{"type":"array","items":{"type":"number"},"minItems":3,"maxItems":3,
             "description":"Centre x, centre y and side length of the view, in world units."},
         "out":{"type":"string","description":"Directory for the PNGs. Default: a new temporary one. A relative path starts from the directory that marrow, or the MCP server, was started in."}
         }})json"},
    {"editor.describe",
     "inspection",
     false,
     "Tell whether an editor has the project open, whether it holds unsaved changes, and what "
     "the person there looks at: animation, time and selection.",
     R"json({"type":"object","properties":{}})json"},
}};

const CliCommand* find_cli_command(std::string_view name) {
    const auto found = std::find_if(
        kCliCommands.begin(), kCliCommands.end(), [&](const CliCommand& command) {
            return command.name == name;
        });
    return found == kCliCommands.end() ? nullptr : &*found;
}

std::string_view first_sentence(std::string_view text) {
    text = text.substr(0U, text.find(". "));
    if (!text.empty() && text.back() == '.') {
        text.remove_suffix(1U);
    }
    return text;
}

void append_row(
    std::string_view name,
    bool mutating,
    std::string_view description,
    std::string* text) {
    constexpr std::size_t kNameWidth = 28U;
    *text += "  ";
    *text += name;
    text->append(name.size() < kNameWidth ? kNameWidth - name.size() : 1U, ' ');
    *text += mutating ? "edit  " : "read  ";
    *text += first_sentence(description);
    *text += '\n';
}

json::Value help_value(
    std::string_view name,
    std::string_view category,
    bool mutating,
    std::string_view description,
    json::Value args_schema) {
    json::Value::Object help;
    help.emplace("name", json::Value(std::string(name), {}));
    help.emplace("category", json::Value(std::string(category), {}));
    help.emplace("mutating", json::Value(mutating, {}));
    help.emplace("description", json::Value(std::string(description), {}));
    help.emplace("args", std::move(args_schema));
    return json::Value(std::move(help), {});
}

} // namespace

const editor::AgentOperationDescriptor* find_operation(std::string_view name) noexcept {
    const editor::AgentOperationDescriptor* const operations =
        editor::agent_operation_descriptors();
    const editor::AgentOperationDescriptor* const end =
        operations + editor::agent_operation_descriptor_count();
    const auto* found = std::find_if(
        operations, end, [&](const auto& operation) { return operation.name == name; });
    return found == end ? nullptr : found;
}

std::string_view reason_unsupported(std::string_view name) noexcept {
    if (name == "redo") {
        return "marrow has no redo: send the edit again.";
    }
    if (name == "agent.permissions.describe") {
        return "editor.describe tells whether the person blocked agents.";
    }
    if (name.substr(0U, 6U) == "agent.") {
        return "The switch for agents is the person's, in the editor's Agent panel.";
    }
    return {};
}

std::string overview_text() {
    std::string text(kIntroduction);
    const editor::AgentOperationDescriptor* operations = editor::agent_operation_descriptors();
    const std::size_t count = editor::agent_operation_descriptor_count();
    std::vector<std::string_view> categories;
    for (std::size_t index = 0U; index < count; ++index) {
        const std::string_view category = operations[index].category;
        if (std::find(categories.begin(), categories.end(), category) == categories.end()) {
            categories.push_back(category);
        }
    }
    for (const std::string_view category : categories) {
        text += '\n';
        text += category;
        text += '\n';
        for (std::size_t index = 0U; index < count; ++index) {
            const editor::AgentOperationDescriptor& operation = operations[index];
            if (operation.category == category &&
                find_cli_command(operation.name) == nullptr &&
                reason_unsupported(operation.name).empty()) {
                const editor::AgentOperationDoc* doc =
                    editor::find_agent_operation_doc(operation.name);
                append_row(
                    operation.name,
                    operation.mutating,
                    doc != nullptr ? doc->description : std::string_view(),
                    &text);
            }
        }
        for (const CliCommand& command : kCliCommands) {
            if (command.category == category) {
                append_row(command.name, command.mutating, command.description, &text);
            }
        }
    }
    return text;
}

std::optional<json::Value> command_help(std::string_view name) {
    if (const CliCommand* command = find_cli_command(name); command != nullptr) {
        return help_value(
            command->name,
            command->category,
            command->mutating,
            command->description,
            json::parse_document(command->args_schema_json).document.value().root);
    }
    const editor::AgentOperationDescriptor* operation = find_operation(name);
    const editor::AgentOperationDoc* doc = editor::find_agent_operation_doc(name);
    if (operation != nullptr && doc != nullptr) {
        return help_value(
            operation->name,
            operation->category,
            operation->mutating,
            doc->description,
            editor::agent_operation_args_schema(*doc));
    }
    return std::nullopt;
}

} // namespace marrow::cli
