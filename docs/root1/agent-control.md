# Maroow Agent Control

## Overview

AI agents and other programs read, edit and draw a Maroow project with the operations
listed below. There are three ways to them:

| Way | For | Needs |
| --- | --- | --- |
| The command `marrow` | An agent with a shell, or a script | Nothing. See [cli.md](cli.md) |
| The MCP server `marrow mcp` | An agent in an application that speaks the Model Context Protocol, such as Claude Code | An entry in the application's [configuration](#configuration) |
| [The socket](#the-socket) of a running editor | A program that controls the editor itself: the project that is open there, its undo history, and imports that the person approves | An editor started with `--agent-port` |

The MCP server runs the command for every call, so what is said of `marrow` here and in
[cli.md](cli.md) holds for its tools as well.

## Configuration

`marrow mcp` needs no package, no port and no running editor. In Claude Code:

```sh
claude mcp add --transport stdio marrow -- /path/to/Maroow/build/marrow mcp /path/to/hero/player_idle.marrow
```

In the configuration file of another client, such as Claude Desktop:

```json
{
  "mcpServers": {
    "marrow": {
      "command": "/path/to/Maroow/build/marrow",
      "args": ["mcp", "/path/to/hero/player_idle.marrow"]
    }
  }
}
```

Leave the project out to name one as `project` in every call. The four tools are described
in [cli.md](cli.md#as-an-mcp-server).

Nobody approves an edit in Marrow, so decide in the client what the agent may do unasked.
In Claude Code the tools are `mcp__marrow__marrow_help`, `mcp__marrow__marrow_read`,
`mcp__marrow__marrow_edit` and `mcp__marrow__marrow_render`. To allow the first two always
and to be asked for `marrow_edit` is a sensible start.

## What Changed for Users of the Python Server

`marrow mcp` replaces the Python server that was in `tools/mcp/`.

| Before | Now |
| --- | --- |
| `server.py`, run in a virtual environment with the `mcp` package | `build/marrow mcp [<project.marrow>]`, nothing to install |
| The editor runs with `--agent-port`; `MARROW_AGENT_PORT` and `MARROW_AGENT_TOKEN` name the port and the token | No editor, no port, no token. When an editor has the project open, edits appear there at once as undo steps |
| Works on whatever the editor has open | Works on the project named by `project`, or at the start of the server |
| 69 tools named like the operations | 4 tools. The operation is the value of `op`, its arguments are `args`, and `marrow_help` lists them |
| An edit stays in the editor until somebody saves | An edit saves the project by itself and keeps a backup in `.marrow-backups/`. When an editor holds unsaved work of the person, the edit waits there with it: `editor.unsaved` is `true`, and the person saves |
| `save` and `export_runtime` wait for approval in the Agent panel | They write at once, inside the project's directory. Only `save` waits for the person when the editor holds unsaved work |
| `"dry_run": true` among the arguments, for some operations | `dry_run` of `marrow_edit`, for every edit |
| `undo` and `redo` of the editor's history | `undo` takes back the last edit that `marrow` made. No `redo`: send the edit again |
| `agent.pause`, `agent.resume`, `agent.terminate`, `agent.permissions.describe` | Not there. The switch is the person's, and `editor.describe` tells whether agents are blocked |
| `import.psd_layers` waits for approval in the Agent panel | Only its dry run works. Without one it answers `review_required`, and nothing waits for anybody. Applying it takes the socket |
| One call at a time | Calls run side by side; edits of one project still take turns |
| The resource `marrow://scene` and the prompt `create-idle-loop` | Gone. `marrow_read` with `scene.describe` returns the scene |
| Results as indented JSON; an error looks like a result | The one line of JSON that the command printed; `isError` is `true` when it failed |

## Security & Safety

- **The `marrow` Command Writes Directly**, and so do the MCP tools, which are that
  command: they run the same operations and ask nobody. An operation writes only inside the
  project's directory, and `marrow` keeps backups of the project; the pictures of `render`
  go where `out` says. While the project is open in an editor, the edits go into that
  editor as undo steps, and `marrow` saves them only when the person has no unsaved
  changes. See [cli.md](cli.md#with-the-editor-open).
- **Undoable Actions**: Every edit that reaches an open editor, from the socket or from
  `marrow`, is a step of the editor's undo history.
- **The Person's Switch**: **Block agents** in the Agent panel refuses every edit, from
  the socket and from `marrow`, until the person allows them again. Reading still works.

These hold for the socket only:

- **Local Only**: It binds to `127.0.0.1` only.
- **Optional Handshake Token**: Launch the editor with `--agent-port <port> --agent-token <secret>`.
  When a token is set, the client's first line must be exactly that token; the
  server replies with an `authenticated` ack before accepting commands.
- **Reviewed File Writes**: `save`, `export_runtime`, and import/pack calls create editor
  review requests instead of writing files immediately.
- **Path Whitelisting**: File-write review requests are limited to the project directory,
  the resolved export directory, and temporary paths under `/tmp`.

## Operations

`op` takes these names, on the socket and in the MCP tools, and `marrow` takes them as its
first argument. `marrow help <operation>` prints the arguments of one, and so does
`marrow_help`. `operations.list` is the source of truth for the category, mutation, review
and dry-run metadata.

There is no separate `move_bone` op - bone motion is expressed as
`set_transform` keyframes, matching the editor's data model.

### Inspection
- `operations.list`: Lists the operations with their metadata.
- `scene.describe`: Returns project metadata and skeleton summary.
- `bones.list`: Lists all bones in the active skeleton.
- `bones.describe`: Returns every bone with its parent and setup pose, in the units
  `set_transform` takes, and where that pose puts it in the world: `world` holds the
  origin and the direction of the bone's x axis, constraints included.
- `animation.list`: Lists all animation names.
- `slots.list`: Lists slots, setup attachments, and bound bones.
- `skins.list`: Lists skins and attachment/constraint counts.
- `attachments.list`: Lists attachments, optionally filtered by skin and slot.
- `constraints.list`: Lists IK, path, transform, and physics constraints.
- `parameters.list`: Lists parameter definitions and groups with preview values.
- `timeline.describe`: Summarizes authored timelines for one animation.
- `timeline.keys`: Lists the keys of one animation with their values, optionally
  filtered by kind, bone and slot. Rotate angles are absolute, as in `set_transform`.
  `loop_sync` marks a lane that `timeline.set_loop_sync` keeps closed.
- `mesh.describe`: Summarizes one mesh attachment.
- `project.diagnostics`: Returns structured project diagnostics. The four legacy
  summary members are preserved with their exact names and types —
  `error_count`, `warning_count`, `project_dirty`, `review_queue_count` — and
  `issue_count` plus an `issues` array are added. `error_count` and
  `warning_count` are now severity counts, which stays numerically identical to
  the previous behaviour because an unsaved project contributes a
  `project.unsaved_changes` warning of its own. Each issue carries a stable
  `code`, a `severity`, an `identity` that is derived only from the coordinates
  of the thing it is about (so it survives edits that move the offending record
  within its vector), a `message`, a typed `target` (`panel`, plus an optional
  `animation`, `vertex_index` and `selection`), an optional `family` naming the
  project overlay vector, and an optional `safe_fix_id` drawn from a three-entry
  allowlist: `remove_orphan_overlay`, `normalize_weights`,
  `reset_preview_reference`. `safe_fix_id` is **omitted** rather than emitted
  empty where no safe repair exists. Collection is read-only: it never dirties
  the project, moves a revision, or repairs anything.
- `export.preview`: Returns resolved export targets without writing files.
- `runtime.validate`: Builds runtime data and returns diagnostics.
- `compare_runtime_export`: Exports JSON/binary files to a temporary directory
  and returns round-trip comparison metrics.
- `agent.permissions.describe`: Returns pause/termination/review state. Not in `marrow`,
  where `editor.describe` tells whether agents are blocked.

### Editing
- `batch`: Applies up to 2000 edit operations as one undo step, or none of them, and
  reports the keys that differ afterwards. `results`, the answers of the commands
  themselves, is left out above 20 commands.
- `animation.create`: Creates an empty animation.
- `animation.duplicate`: Deep-copies an effective animation under a new name.
- `animation.rename`: Renames an animation and cascades project references.
- `animation.delete`: Deletes an animation; deleting the last animation is rejected.
- `animation.set_duration`: Sets an animation's explicit duration, not before its last key.
- `timeline.retime_keyframes`: Moves up to 4096 keys by one delta, or none of them when
  one would come before time 0 or reach another key. Transform, deform, draw-order,
  event, slot-color, slot-attachment and inherit keys are supported; same-time events
  use `ordinal`.
- `timeline.scale_key_times`: Scales the times of selected keys about the first or the
  last of them. A collision rejects the whole call.
- `timeline.set_interpolation`: Replaces the outgoing easing of selected keys.
- `timeline.set_curve_mode`: Makes the easing of transform and slot-color keys manual or
  automatic.
- `timeline.set_loop_sync`: Keeps a key at the animation's end equal to the one at time
  zero, per timeline.
- `set_transform`: Creates or updates a keyframe, with its easing if `interpolation` is
  given. Rotation `angle` is the absolute local value shown in the editor; the project
  authoring layer converts it to the runtime format's setup-relative rotate key.
- `remove_transform_keyframe`: Removes a keyframe at a given time.
- `set_inherit_keyframe` / `remove_inherit_keyframe`: Edits stepped bone inherit timelines.
- `set_draw_order_keyframe`: Creates or replaces a full-slot-stack draw-order keyframe.
- `remove_draw_order_keyframe`: Removes a draw-order keyframe at a given time.
- `set_event_keyframe` / `remove_event_keyframe`: Edits event timelines.
- `set_deform_keyframe` / `remove_deform_keyframe`: Edits mesh deform timelines.
- `set_vertex_weights` / `normalize_weights`: Edits weighted mesh influences.
  Every accepted write is canonicalized: non-positive influences are dropped,
  duplicate bones are merged, influences are sorted by descending weight then
  skeleton order, capped at four, and normalized. `normalize_weights` takes an
  optional `vertices` array of indices; absent means every vertex.
  **MAR-175 behaviour change (C1):** `set_vertex_weights` now rejects an
  explicit `"normalize": false` with `invalid_request`. Canonicalization is
  unconditional, so the flag has no implementable meaning -- honouring it
  re-opens the two defects where a committed write could not be saved, and
  ignoring it would report success for a request that was not carried out.
  Omitting the flag and passing `true` are unaffected.
  **MAR-175 behaviour change (C2):** `normalize_weights` now also drops, merges,
  sorts, and caps rather than only rescaling, because the narrow version could
  leave a project `save_project()` refuses. Its name, arguments, `no_change`
  disposition, and the message `Mesh weights already normalized.` are unchanged.
- `mesh.rebind_weights`: Re-expresses weighted-mesh bind offsets in each bone's
  setup frame. Takes the same `skin`/`slot`/`attachment` triple plus an optional
  `vertices` scope. Never changes which bones influence a vertex, never changes
  a weight, and never touches mesh topology.
- `mesh.generate_weights`: Regenerates a weighted mesh's influences from an
  explicit candidate-bone set, using inverse-square distance to each candidate's
  setup-pose bone segment (parent world origin to own world origin). Takes the
  same `skin`/`slot`/`attachment` triple, an optional `vertices` scope, and a
  **required** `bones` array. `bones` has no default: omitting it is a rejection,
  not "use every bone", because silently widening the candidate set is exactly
  what the operation must not do. An empty array, a repeated name, an
  unresolvable name, and a bone whose setup transform is singular are all
  rejections; a singular candidate fails the whole call rather than being
  silently excluded. The dry-run payload carries `candidate_bone_count` in
  addition to the family's shipped fields; the other three weight operations'
  payloads are unchanged.

  The result is **deterministic**: the same project, skeleton, candidates and
  scope produce bit-identical weights and bind offsets across runs and across
  the GUI, agent and MCP surfaces, independently of the playhead and of the
  order the candidates were listed in. That guarantee holds **within one
  binary**; cross-compiler and cross-architecture identity is not claimed,
  because floating-point contraction is unconstrained in this build. Generation
  is deterministic but not bit-exactly idempotent, so a repeated call may
  legitimately report a change of a few ULPs.
- `set_slot_color_keyframe` / `remove_slot_color_keyframe`: Edits slot RGBA timelines.
- `set_attachment_keyframe` / `remove_attachment_keyframe`: Edits attachment timelines.
- `edit_ik_constraint`: Modifies IK constraint properties.
- `edit_path_constraint`: Modifies path constraint properties.
- `edit_transform_constraint`: Modifies transform constraint properties.
- `edit_physics_constraint`: Modifies physics constraint properties.
- `constraint.rename` / `constraint.delete`: Renames or deletes a constraint and updates
  the skins that name it.
- `parameter.set`: Sets a parameter's preview value; the project does not change.
- `deformer.create`, `keyform.capture`, `expression.create`, `lip_sync.map`: Author
  deformers, their keyforms, expressions and lip-sync mappings.
- `undo` / `redo`: Navigates the edit history. With `marrow`, `undo` takes back the last
  edit that `marrow` made, and there is no `redo`; see
  [cli.md](cli.md#taking-an-edit-back).

### Management

`marrow` runs `save` and `export_runtime` at once and does not have `agent.*`; for imports
see [cli.md](cli.md#imports). On the socket, `save`, `export_runtime`, `import.*` and
`atlas.pack` return a review payload and require approval from the editor Agent panel
before files are written. Of the import and pack operations, approval executes only
`import.psd_layers`; the others validate and queue local targets, and the files come from
the command-line tools such as `spine_to_marrow`.

- `save`: Queues a reviewed `.marrow` project save request.
- `export_runtime`: Queues a reviewed `.mskl` / `.matl` / optional `.mbin` export request.
- `import.spine_json`: Validates or queues a reviewed Spine JSON import target.
- `import.spine_atlas`: Validates or queues a reviewed Spine atlas import target.
- `import.psd_layers`: Validates or queues reviewed PSD skeleton/atlas targets.
- `atlas.pack`: Validates or queues a reviewed atlas pack target.
- `agent.pause` / `agent.resume` / `agent.terminate`: Controls mutating operation intake.

## Examples

These show a request as the socket takes it. With `marrow` and with the MCP tools, the
operation and its arguments are the same, except that `dry_run` is no argument there: it is
the option `--dry-run`, or the argument `dry_run` of `marrow_edit` beside `args`.

Animation catalog mutations are written to the ordered project animation edit
log. Every catalog operation supports `dry_run`; a dry run validates against a
copy and does not modify the project or undo history.

```json
{"op":"animation.duplicate","args":{"source":"idle","name":"idle_variant","dry_run":true}}
```

The same with `marrow`, and as the arguments of the tool `marrow_edit`:

```sh
marrow animation.duplicate hero/player_idle.marrow source=idle name=idle_variant --dry-run
```

```json
{"op":"animation.duplicate","args":{"source":"idle","name":"idle_variant"},"dry_run":true}
```

`timeline.retime_keyframes` applies one atomic delta to all selectors. A delta that
another key or time 0 leaves no room for is refused with `invalid_request`, and the
message names the largest one that fits; only a drag in the editor stops there by itself.
The optional `snap` flag defaults to `false`; `frames_per_second`, which only `snap` uses,
defaults to the project timeline FPS. An event selector's zero-based `ordinal`
distinguishes events that share the same time.

```json
{
  "op": "timeline.retime_keyframes",
  "args": {
    "delta": 0.05,
    "keys": [
      {
        "kind": "transform",
        "animation": "idle",
        "bone": "spine",
        "channel": "translate",
        "time": 0.5
      },
      {
        "kind": "event",
        "animation": "idle",
        "time": 0.5,
        "ordinal": 1
      }
    ],
    "dry_run": true
  }
}
```

## The Socket

An editor started with `--agent-port <port>` listens on `127.0.0.1`, and so does one whose
Agent panel was told to start the socket. Client and editor send lines of JSON. They look
like JSON-RPC, with `op` and `args` in place of `method` and `params`:

1. If the editor has a token, the client first sends the token as a line of its own. The
   answer is `{"jsonrpc":"2.0","result":{"ok":true,"message":"authenticated"},"id":"auth"}`.
   After a wrong token the editor answers with an `error` and closes the connection.
2. Then every request is one line, and so is its answer:

```json
{"jsonrpc":"2.0","id":"5f0c…","op":"timeline.keys","args":{"animation":"idle"}}
{"id":"5f0c…","jsonrpc":"2.0","result":{"ok":true,"op":"timeline.keys","scene_delta":{…},…}}
```

- `id` is text, and no other request of any client has the same one.
- `result` has the members described in [cli.md](cli.md#results), but neither `saved` nor
  `editor`. `ok` is `false` when the operation was refused.
- Send one request at a time.
- `dry_run` is an argument here, of the operations whose `dry_run_supported` is `true` in
  `operations.list`.
- When the connection breaks before the answer has come, the edit may have been done all
  the same. Read the project before you send it again.
- After a line that is not JSON the editor answers with an `error` and closes the
  connection.

### When the Editor Is Busy

Commands of the socket, reading ones too, wait while the person drags something, uses a
field, a button or a drop-down, or answers a dialog. After 25 seconds the editor withdraws
the command and answers with the error code `editor_busy`. Nothing was done then, and the
command can be sent again. Wait for an answer for longer than that, such as 30 seconds.

The editor serves one client at a time; another one is not read before the first
disconnects. A client keeps its connection open until it has the answer. When it closes it
earlier, or only its sending side, the command does not run, unless the editor has begun
with it, and the answer is `connection_closed`.

## Developer Guide

`AgentCommandDispatcher` (`src/editor/agent_dispatch.cpp`) runs every operation, for the
socket as for `marrow`. `marrow mcp` (`src/cli/mcp.cpp`) knows none of them: it starts
`marrow` for every call and returns what that printed.

A new operation needs

1. a row in `kOperationSpecs` (`src/editor/agent_dispatch.cpp`), with its handler in one of
   the `agent_handlers_*.cpp`,
2. a row in `kOperationDocs` (`src/editor/agent_operation_schemas.cpp`) with its description
   and the JSON Schema of its arguments,
3. a row in `kExpectedOperations` (`src/samples/agent_dispatch_smoke.cpp`), and
4. a line in the list above.

`marrow help`, the check of the arguments and the MCP tools read the first two. The test
`marrow.agent_dispatch_smoke` fails when one of the first three is missing, and
`marrow.registry_claims` when a document still names the old number of operations.

## Validation

```sh
cmake --build build
ctest --test-dir build -R 'marrow\.(cli|mcp|agent_dispatch_smoke|agent_socket_transport)' --output-on-failure
```

[tools/mcp/README.md](../../tools/mcp/README.md) tells how to check `marrow mcp` with the
client of the official MCP SDK.
