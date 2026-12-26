#pragma once

#include "marrow/editor/agent_dispatch.hpp"
#include "marrow/runtime/json.hpp"

namespace marrow::editor {
class EditorSession;
}

namespace marrow::cli {

/// @brief `marrow render`: draws poses of the open project to PNG files. The project is not saved.
/// @param args Must fit the schema of `render`, as `arguments_problem` checks.
editor::AgentDispatchResult render(
    editor::EditorSession& session,
    const runtime::json::Value& args);

} // namespace marrow::cli
