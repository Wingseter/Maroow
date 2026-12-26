# Maroow Agent Control (MCP) Documentation

## Overview

Maroow Agent Control allows AI agents to interact with the Maroow 2D animation editor via the Model Context Protocol (MCP). This enables automated rigging, animation, and project management using natural language.

There are two MCP servers. `marrow mcp` needs no Python and no running editor; it is described in
[cli.md](cli.md#as-an-mcp-server). This page is about the older one in `tools/mcp`, which drives a
running editor over its socket, and about that socket.

## Security & Safety

- **Local Only**: The agent socket binds to `127.0.0.1` only.
- **Optional Handshake Token**: Launch the editor with `--agent-port <port> --agent-token <secret>`.
  When a token is set, the client's first line must be exactly that token; the
  server replies with an `authenticated` ack before accepting commands.
- **Undoable Actions**: Every mutation performed by an agent is pushed to the editor's undo stack.
- **Reviewed File Writes**: Agent `save`, `export_runtime`, and import/pack calls create
  editor review requests instead of writing files immediately.
- **Path Whitelisting**: File-write review requests are limited to the project directory,
  the resolved export directory, and temporary paths under `/tmp`.
- **The `marrow` Command Writes Directly**: It runs the same operations and asks nobody.
  It writes only inside the project's directory and keeps backups. While the project is
  open in an editor, its edits go into that editor as undo steps, and it saves them only
  when the person has no unsaved changes. See [cli.md](cli.md#with-the-editor-open).
- **The Person's Switch**: **Block agents** in the Agent panel refuses every edit, from
  the socket and from `marrow`, until the person allows them again. Reading still works.

## Implemented Scope

The dispatcher and the MCP facade expose the same operations, listed below by
category. `operations.list` is the protocol source of truth for their category,
mutation, review, and dry-run metadata, and `marrow help <operation>` prints the
arguments of one.

`save`, `export_runtime`, `import.*` and `atlas.pack` return a review payload and
require approval from the editor Agent panel before files are written. Of the
import and pack operations, approval executes only `import.psd_layers`; the others
validate and queue local targets, and the files come from the command-line tools
such as `spine_to_marrow`.

There is no separate `move_bone` op - bone motion is expressed as
`set_transform` keyframes, matching the editor's data model.

## When the Editor Is Busy

Commands of the socket, reading ones too, wait while the person drags something, uses a
field, a button or a drop-down, or answers a dialog. After 25 seconds the editor withdraws
the command and answers with the error code `editor_busy`. Nothing was done then, and the
command can be sent again.

The editor serves one client at a time; another one is not read before the first
disconnects. A client keeps its connection open until it has the answer. When it closes it
earlier, or only its sending side, the command does not run, unless the editor has begun
with it, and the answer is `connection_closed`.

## MCP Tools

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
- `undo` / `redo`: Navigates the edit history.

### Management
- `save`: Queues a reviewed `.marrow` project save request.
- `export_runtime`: Queues a reviewed `.mskl` / `.matl` / optional `.mbin` export request.
- `import.spine_json`: Validates or queues a reviewed Spine JSON import target.
- `import.spine_atlas`: Validates or queues a reviewed Spine atlas import target.
- `import.psd_layers`: Validates or queues reviewed PSD skeleton/atlas targets.
- `atlas.pack`: Validates or queues a reviewed atlas pack target.
- `agent.pause` / `agent.resume` / `agent.terminate`: Controls mutating operation intake.

## Protocol Examples

Animation catalog mutations are written to the ordered project animation edit
log. Every catalog operation supports `dry_run`; a dry run validates against a
copy and does not modify the project or undo history.

```json
{"op":"animation.duplicate","args":{"source":"idle","name":"idle_variant","dry_run":true}}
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

## Configuration

Add the following to your Claude Desktop configuration:

```json
{
  "mcpServers": {
    "marrow": {
      "command": "python3",
      "args": ["/path/to/Maroow/tools/mcp/server.py"]
    }
  }
}
```

## Developer Guide

The system uses a **Single Shared Core** architecture. The `AgentCommandDispatcher` in C++ processes JSON commands, which are sent via a TCP socket from the Python MCP server.

## Validation

```bash
cmake --build build --target marrow_agent_dispatch_smoke
./build/marrow_agent_dispatch_smoke
python3 -m py_compile tools/mcp/server.py tools/mcp/test_client.py tools/mcp/tools/editing.py tools/mcp/tools/inspection.py
```

For socket/MCP end-to-end validation, launch the editor with an agent port and
then run the MCP smoke client:

```bash
./build/marrow_editor_shell --agent-port 9876
python3 tools/mcp/test_client.py
```
