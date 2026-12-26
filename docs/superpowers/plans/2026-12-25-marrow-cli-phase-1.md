# Marrow CLI — Phase 1: the in-process route

**Goal:** an agent goes from reading a rig to a saved, visually checked edit using
nothing but `marrow` commands. In this phase the CLI always opens the project
in-process, with no window, works through `AgentCommandDispatcher` /
`EditorSession`, and saves.

**Not in this phase:** routing to a running editor (phase 2), generating the MCP
server from a shared schema (phase 3), creating bones, slots or meshes.

**Baseline (2026-12-25, `a9bf7c1` plus the user's uncommitted edits, macOS):**
`cmake --build build` exit 0, `ctest` 30/30. Work on top of the uncommitted edits
and leave them as they are. Do not commit unless asked.

Six milestones, done in order. Each ends with `cmake --build build -j 8` and
`ctest --test-dir build --output-on-failure` green. When one is finished, update
its line under [Progress](#progress); nothing else needs recording.

## What the code does today

Checked against the source; the plan depends on each of these.

- Headless dispatch is `EditorSession::open` plus `AgentCommandDispatcher::dispatch`
  (`src/c_api/marrow_c.cpp:1571-1638`). The C ABI drops the load error text
  (`:1588`) and has no way to pass options, so the CLI uses the C++ API directly.
- `save` and `export_runtime` only enqueue a review
  (`src/editor/agent_handlers_management.cpp:210-232`). The GUI performs them on
  Approve (`src/editor/shell_agent_panel.cpp:148-170`). `apply_agent_review` runs
  only `import.psd_layers` (`src/editor/agent_dispatch.cpp:1153-1175`); the other
  imports and `atlas.pack` are acknowledged, never run (`shell_agent_panel.cpp:186`).
- Registry rows hold no argument information (`agent_dispatch.cpp:30-99`). Schemas
  live in `tools/mcp/tools/{inspection,editing}.py`. `tools/mcp/test_client.py:103-180`
  compares `operations.list` rows by exact dict equality, so those rows must not
  gain members.
- `set_transform` takes an **absolute** local rotation and stores a setup-relative
  key (`include/marrow/editor/project.hpp:136-142`, `src/editor/project.cpp:392-415`).
  A runtime rotate timeline carries `setup_rotation`
  (`include/marrow/runtime/animation.hpp:179`); translate, scale and shear keys are
  absolute already.
- The GUI timeline lists keys from the materialized runtime animation
  (`src/editor/timeline_model.cpp:71`). The runtime drops a lane whose only key is
  at time 0 and equals the setup pose (`src/runtime/skeleton_animation.cpp:265-337`).
- History entries are whole before/after snapshots, and `apply_history` restores a
  snapshot from any current state (`src/editor/session.cpp:1124-1134`, `1575-1677`).
  Entry merging and the 100-entry cap (`:1394-1416`) make "count the undo entries"
  unusable for rolling a group back.
- `parameter.set` changes preview state only, never the project
  (`src/editor/agent_handlers_parameters.cpp:378-384`).
- The registry has 66 rows: 41 `edit`, 12 `inspection`, 3 `validation`, 10
  `management`. The mutating rows outside `edit` are exactly `save`,
  `export_runtime`, `import.spine_json`, `import.spine_atlas`, `import.psd_layers`
  and `atlas.pack`; the last four default to `dry_run: true`
  (`agent_handlers_management.cpp:243`) and then answer `ok` without doing anything.
  The three files that hold all 41 edit handlers write no files, so restoring the
  session undoes everything an edit did.
- The socket answers an unparseable line with an error and keeps the connection
  (`src/editor/agent_socket.cpp:489-497`), so with no token an HTTP POST whose body
  is a command line is dispatched. Every `AgentCommandContext` in the tree is built
  as `{session, control}` (`shell_main.cpp:737`, `shell_state.hpp:1025`,
  `marrow_c.cpp:1620`, three tests).
- Offscreen Metal with no window works on this host: an RGBA8 target read back with
  `read_sokol_rgba8_image` (`src/renderer/gpu_readback_metal.mm`) produced a correct
  500×500 PNG today. `docs/agent-notes/known-limitations.md` L-G3 is out of date.
  Two runs over the same project gave byte-identical PNGs, and saving a `spine`
  rotate key of 40 at 0.25 in `idle` changed the 0.25 image and left the 0 image
  identical, so the final check below is achievable as written.
- `load_png_texture_or_white` substitutes a white texel when the atlas image is
  missing and reports it only through `TextureImageLoadResult::loaded_from_file`
  (`include/marrow/renderer/module.hpp:397`, `:538`).
- The exported skeleton has the source skeleton's file name
  (`src/editor/project.cpp:84-92`, `242-246`), so an export directory equal to the
  project directory would overwrite the source.
- Nothing in `src/` or `include/` takes a file lock, so two processes that each
  open, edit and save the same project silently lose one of the edits.
- `no_change` is raised only where an authoring or commit step reports
  `changed == false` (seven sites in `agent_handlers_editing.cpp`, two in
  `agent_handlers_parameters.cpp:162-173`, and `commit_or_error`); a missing target
  is `not_found`.
- `remove_transform_keyframe` looks the lane up with `find_transform_timeline_edit`
  (`agent_handlers_editing.cpp:753`), so it cannot remove a key of an imported lane
  that has no project edit yet. On the fixture 15 of the 35 keys the runtime holds
  answer `not_found` "Timeline edit not found." (every transform key of `aim` and
  `attack`, and `idle` `root` translate and `spine` translate, scale, shear). Keys of
  the other kinds are removable today, and `set_transform` on such a lane keeps its
  imported keys.
- `write_file_atomically` creates its temporary with `mkstemp` and renames it
  (`src/editor/atomic_file_write.cpp:107-118`) without setting a mode, so every save
  leaves the project at 0600 whatever it was before. Project saves, preferences and
  PSD reimport output all go through it.
- Each edit re-serializes and rebuilds the whole project, so cost grows with what a
  session has already added: on the fixture, 500 `set_transform` in one session take
  5.5 s, 1000 take 18 s and 2000 take 62 s, with about 300 MB peak memory. That is the
  default build, which has no optimization; Release is about 5 times faster.
- The editor watches only the skeleton and atlas files
  (`current_runtime_asset_paths`, `src/editor/shell_asset_watch.cpp:95-106`). It does
  not notice a changed `.marrow`, and saving from it overwrites what the CLI wrote.

## Decisions

| Decision | Why |
| --- | --- |
| Every registry operation is a subcommand under its own name: `marrow <operation> <project> key=value…`. Only `help`, `run` and `render` are CLI words | One rule for all operations, the same names as MCP and `help`, and no per-operation CLI code to drift |
| An edit command saves by itself | In-process, an unsaved edit dies with the process, so "applied" has to mean "written". `--dry-run` is how to not write |
| One dry-run switch, `--dry-run`. For edits it really applies them in memory, reports what changed, rolls back and writes nothing. Without it a command always means "do it" | The per-operation `dry_run` argument only validates arguments, nine edit operations lack it, and on the import operations it defaults to true, which would let `marrow import.spine_json …` exit 0 having imported nothing |
| All-or-nothing is a registry operation, `batch`, backed by a session edit group | Phase 2 can send the same JSON to the GUI and get the same atomicity and a single undo step. "Do not save on failure" in the CLI would have to be redone there |
| An edit returns `changes`: the animation and key differences between before and after | One implementation covers every timeline operation, including side effects the caller cannot predict (extended durations, loop-sync keys, auto curves). Constraint, weight and parameter edits are read back with the existing list operations |
| Two new read operations, `bones.describe` and `timeline.keys`; `bones.list` and `timeline.describe` stay as they are | The smoke compares `timeline.describe` payloads for equality and existing callers would pay for data they did not ask for. The cost is the checklist below |
| Argument documentation is a checked-in C++ table generated from the Python schemas, with a CTest gate. `marrow help <operation>` prints the JSON Schema | Nothing is transcribed by hand, nested selector shapes survive, and the gate is exact. Phase 3 reverses the direction of generation and throws nothing away |
| Direct writes are a field of `AgentCommandContext`, default `Review`; only the CLI sets `DirectInProject` | Socket, C ABI and GUI keep today's behaviour, so no existing assertion changes, and phase 2 can grant it per connection |
| "Inside the project directory" means under the directory that contains the opened `.marrow`, compared after `weakly_canonical` | Separate from the review whitelist (`agent_dispatch.cpp:613-631`), which also admits `/tmp` and the export directory and stays untouched |
| Backups go to `<dir>/.marrow-backups/`, which holds a `.gitignore` containing `*` | Beside the file, so they travel with the project; the self-ignoring directory keeps `git status` clean without touching the user's ignore files (checked with git) |
| Two kinds of backup with separate limits: `user`, a version the tool did not write, copied before the tool overwrites it; and `agent`, a copy of each version the tool wrote. Newest 20 of each | The tool's own saves can then never push out a version the user made, which is the one the backup exists for. Comparing the file with the newest `agent` copy tells the two apart with no digest and no state file |
| A writing command holds an exclusive lock on `.marrow-backups/<file name>.lock` from before it opens the project until it exits: `flock` on POSIX, `LockFileEx` on Windows, waiting 30 s unless `--lock-wait` says otherwise | Parallel edit commands then queue instead of overwriting each other. The OS drops both kinds of lock when the process dies, the file sits in the self-ignoring directory, and a lock on the project file itself would not survive the atomic rename |
| Inside a batch a sub-command that answers `no_change` is skipped and listed in `unchanged`; it does not fail the batch | Re-running a command file after changing two lines is the normal loop, and `no_change` can only mean the project already has that state |
| A batch takes up to 2000 commands | An authored animation is 300 to 500 commands and must stay one atomic step; 2000 is where a batch on the fixture still finishes in about a minute |
| `export_runtime` follows the same rule, makes no backup, and refuses to export onto the project's own skeleton | Exports are derived files; the overwrite case is real |
| `save` gains an optional `path` (Save As), `.marrow` extension required | Makes "outside is refused" expressible; the extension rule stops it overwriting `.mskl`, `.matl` or `.png` files of the bundle |
| A line the socket cannot parse closes the connection | Closes the HTTP POST hole for in-memory edits as well. `MarrowClient` already drops a connection after an error envelope |
| `render`: one PNG per time, opaque background, one frame shared by all requested poses, the frame returned and accepted back, optional bone overlay drawn on the CPU, output in a fresh temporary directory by default. Apple only | Separate files need no compositing or text; a reusable frame is what makes a before/after pair comparable; the overlay shows bones that carry no art |
| Exit codes 0, 1, 2. Output is the dispatcher's result JSON unchanged, one compact line | The reason is in `error.code`; no second vocabulary beside MCP's |

## CLI contract

```
marrow help [<operation> | run | render]
marrow <operation> <project.marrow> [key=value ...] [--args '<json object>'] [--dry-run] [--lock-wait <seconds>]
marrow run <project.marrow> <file | -> [--dry-run] [--lock-wait <seconds>]
marrow render <project.marrow> [key=value ...]
```

- `key=value`: split at the first `=`. The value is parsed as JSON; if that fails it
  is a string (`bone=spine`, `time=0.25`, `'slots=["a","b"]'`, `attachment=null`).
  `--args` supplies the whole argument object instead and cannot be combined with
  `key=value`.
- The project path is always required, also for operations that could run without
  one; `marrow help` is the way to look around with no project.
- Arguments that do not fit the operation's schema are exit 2: a name it does not list, a
  missing required one, a wrong type, or a value outside its choices or limits. The message
  names the argument and what it takes. The same holds for every command in a `batch` or
  `run`, with its index, and for `render`. The dispatcher ignores an unknown name and reads
  `merge="yes"` as false, so without this a small mistake is an edit the caller did not ask
  for, reported as success.
- `run` reads one JSON document from the file or stdin: either `batch`'s argument
  object or a bare array of `{"op","args"}` commands. The object's members are
  `commands` and `label`; anything else is exit 2, and for `dry_run` the message
  names `--dry-run`.
- stdout carries exactly one line: `serialize_compact` of
  `AgentCommandDispatcher::result_to_json`, i.e.
  `{"ok","message","scene_delta","op","category","mutating","error":{"code"},…}`.
  Errors raised by the CLI itself use the same shape. The only member the CLI adds
  is `saved`. `marrow help` with no argument prints plain text instead.
- Exit 0: the requested effect happened (for `--dry-run`, the report was produced).
  Exit 1: refused or failed; the project file is unchanged. Exit 2: the command
  line was wrong and nothing was dispatched.
- A command that can write (an edit, `batch`, `run`, `save`, `export_runtime`,
  each without `--dry-run`) takes the project lock before it opens the project and
  holds it until the process exits. It retries every 50 ms for 30 s, or for
  `--lock-wait` seconds (0 means one attempt), then exits 1 with `project_busy`,
  naming the lock file. Reads, dry runs, `render` and `help` take no lock, and
  `--lock-wait` on them is exit 2: a save is an atomic rename, so a reader sees the
  old file or the new one. A missing project file is `project_open_failed` before
  anything is created.
- The CLI dispatches with `write_policy = DirectInProject` and routes by registry row:

| Operation | What the CLI does |
| --- | --- |
| `undo`, `redo`, `agent.pause`, `agent.resume`, `agent.terminate` | exit 1, `needs_running_editor`: they act on a session that outlives the command |
| category `edit` otherwise, except `batch` | wraps it as a one-command `batch`, then saves |
| `batch`, and `run` | dispatches `batch`, then saves |
| `save`, `export_runtime` | dispatches it |
| `import.*`, `atlas.pack` | sets `dry_run` to whether `--dry-run` was given, then dispatches it |
| `inspection`, `validation`, `agent.permissions.describe` | dispatches it |

- Whatever the route, a result whose `review` is not null was queued, not done (the
  dispatcher reports it as `ok: true`, "Agent request queued for review."): print it
  with `ok` false, exit 1. In this phase that is every `import.*` and `atlas.pack` call
  without `--dry-run`. A `review: null` member is a dry-run answer, not a queue.
  - `import.psd_layers`: `review_required`,
    `import.psd_layers needs approval in a running editor; nothing was written.`
  - `import.spine_json`, `import.spine_atlas` and `atlas.pack`: `unsupported`,
    `<operation> only checks its arguments, with --dry-run; nothing was written.` The
    editor's button for these only acknowledges the request
    (`shell_agent_panel.cpp:149-190`), so sending anybody there would be wrong. For the
    two Spine operations the message goes on to name `spine_to_marrow <in> <out>`, which
    does the import.

- After a successful non-dry-run batch, by its `project_changed` and
  `preview_changed`:
  - project changed: dispatch `save`. If it fails, print the save's error, exit 1;
    the file is unchanged. The save is refused with `project_changed_on_disk` when the
    project file no longer holds the bytes that were loaded: the editor and git do not
    take the lock. Otherwise print the batch result with
    `"saved":{"path":"<abs>","backup":"<abs>"|null}` added, exit 0.
  - only preview changed (a lone `parameter.set`): exit 1, `no_persistent_change`,
    "only preview state changed, and that does not outlive the command".
  - neither (every command is listed in `unchanged`, or `normalize_weights` found
    the weights already normalized): exit 0 with `"saved":null` and no backup; the
    project already is as requested.
- `--dry-run` is accepted on edits, `run`, `import.*` and `atlas.pack`; on any other
  command it is exit 2. A `dry_run` key among the arguments is exit 2 with a message
  that names `--dry-run`.
- CLI error codes: `usage`, `unknown_operation` (both exit 2), `project_open_failed`,
  `project_busy`, `lock_failed`, `project_changed_on_disk`, `needs_running_editor`,
  `review_required`, `no_persistent_change`, `atlas_image_missing`, `render_failed`,
  `render_unsupported`, `render_unavailable`, `internal_error`.

## Adding a registry operation

M2 adds two and M3 adds one (66 → 68 → 69). Each time:

1. Row in `kOperationSpecs` (`src/editor/agent_dispatch.cpp:30`). Keep the row shape
   `    {"name", …}`; `tools/docs/check_registry_claims.py` counts those lines.
2. Same row, same position, in `kExpectedOperations`
   (`src/samples/agent_dispatch_smoke.cpp:42`, array size too), and invoke the
   operation at least once in that smoke (`expect_complete_coverage`, `:317`).
3. A `types.Tool` in `tools/mcp/tools/inspection.py` or `editing.py`, then
   regenerate the schema table (M1).
4. The two literals at `tools/mcp/test_client.py:53` and `:55`.
5. Present-tense totals: run `python3 tools/docs/check_registry_claims.py .` and fix
   what it reports (two in `docs/root1/editing-gap-analysis.md`, one in
   `docs/root1/refector.md`), plus `docs/agent-notes/validation.md:254`.

## M1 — The `marrow` executable: reads and `help`

**Files:** new `src/cli/` (entry point, argument parsing, command routing);
`CMakeLists.txt` (target `marrow`, linking `marrow_editor` only); new
`tools/mcp/export_operation_schemas.py`; new generated
`src/editor/agent_operation_schemas.inc` and `src/editor/agent_operation_schemas.cpp`
(added to `marrow_editor`, `CMakeLists.txt:499`); `include/marrow/editor/agent_dispatch.hpp`;
new `tools/tests/test_marrow_cli.py`.

- **Schema table.** The generator stubs `mcp.types.Tool` with a plain class before
  importing `tools.inspection` and `tools.editing` (CTest's Python has no MCP SDK),
  then writes one row per tool, in `get_tools()` order: name, description, and the
  input schema as compact JSON, each its own raw string literal with a delimiter the
  generator has checked does not occur in the text (the largest is 2.3 KB today,
  well under MSVC's 16 KB limit per literal). `--check` regenerates in memory and
  exits 1 on any difference. Register it as CTest `marrow.operation_schemas`
  next to `marrow.mcp_transport` (`CMakeLists.txt:1439`).
- **C++ side.** `find_agent_operation_doc(name)` returns `{name, description,
  args_schema_json}` or null. Extend `validate_agent_operation_registry`
  (`agent_dispatch.cpp:1125`) to fail when a registry operation has no row or a row
  has no operation; the smoke already calls it (`agent_dispatch_smoke.cpp:1325`).
- **CLI.** Open with `EditorSession::open`; on failure print the load error's
  `format()` text, `project_open_failed`. Implement the contract above for the
  `inspection`, `validation` and `agent.*` rows. Until M5 every mutating row and
  `run`, and until M6 `render`, are exit 1 with code `unsupported` and a message
  saying so.
- **`marrow help`** (text): the grammar, the exit codes, the save and dry-run rules
  in a few lines, the sentence "Close the project in the Marrow editor before
  editing it here: the editor does not reload it and its next save overwrites these
  edits.", then one line per operation grouped by category: name, `read` or `edit`,
  and the first sentence of its description. **`marrow help <operation>`**
  (JSON): `{"name","category","mutating","description","args":<schema>}`. `run` and
  `render` get hand-written entries of the same shape in the CLI source.

**Edge cases:** project path missing or not a file; unknown operation (exit 2, and
name `marrow help`); `key` empty or no `=`; `--args` that is not a JSON object; a
value that is valid JSON but meant as a string must go through `--args`. New
`marrow_editor` sources must not include shell, ImGui, SDL or sokol headers
(`tools/tests/test_project_subsystem_boundary.py`).

**Acceptance** (`tools/tests/test_marrow_cli.py <path to marrow>`, registered as
CTest `marrow.cli` with `$<TARGET_FILE:marrow>`; it copies `player_idle.marrow`,
`player_idle.mskl`, `player_idle.matl` and `player_fixture.png` to a temporary
directory and never touches `assets/`):

- `marrow help` exits 0 and names `set_transform`; `marrow help set_transform` is
  JSON whose `args.properties` has `angle` and `channel`.
- `marrow scene.describe <copy>` exits 0 with `scene_delta.bone_count == 16`.
- `marrow nope <copy>` exits 2; `marrow scene.describe missing.marrow` exits 1 with
  `project_open_failed`; `marrow set_transform <copy> …` exits 1 and the copy's
  bytes are unchanged.
- Changing one description in `editing.py` makes `marrow.operation_schemas` fail;
  regenerating makes it pass. Revert the probe edit.

## M2 — Reads: `bones.describe` and `timeline.keys`

**Files:** `src/editor/agent_handlers_inspection.cpp`; new
`src/editor/agent_timeline_keys.cpp` (key listing, declared in
`agent_dispatch_internal.hpp`, reused by M3); `src/editor/agent_handlers_editing.cpp`
(the removal fix below); the checklist above; new
`src/tests/agent_headless_tests.cpp` (links `marrow_editor`, CTest
`marrow.agent_headless`; it never writes under `assets/`, and the cases that save
in later milestones work on temporary copies).

Both are `inspection`, not mutating, and read `session.runtime_data()`, the source
the GUI timeline uses. Numbers that come from runtime floats are rounded to six
decimals before they are emitted, so `0.3` prints as `0.3` and still selects its
key (selectors match within `1e-6`).

**`bones.describe`** takes no arguments and returns the bones in skeleton order:

```json
[{"name":"root","parent":null,"x":0,"y":0,"rotation":0},
 {"name":"transform_source","parent":"root","x":180,"y":40,"rotation":30,
  "scale_x":1.3,"scale_y":0.8,"shear_x":8,"shear_y":-4}]
```

Setup-pose local values, in the units `set_transform` takes. `scale_*` is omitted
when 1, `shear_*` when 0, `inherit` when `normal`; the description says so.

**`timeline.keys`** takes `animation` (required), and optional `kind`, `bone`,
`slot`, `include_offsets`:

```json
{"animation":"idle","duration":1,"lanes":[
 {"kind":"transform","bone":"arm_l","channel":"rotate","keys":[
   {"time":0.25,"angle":90,"interpolation":"linear"},
   {"time":0.5,"angle":45,"interpolation":"linear"}]},
 {"kind":"transform","bone":"spine","channel":"translate","keys":[{"time":0.5,"x":0,"y":54,"interpolation":[0.25,0,0.75,1]}]},
 {"kind":"inherit","bone":"arm_l","keys":[{"time":0,"inherit":"normal"}]},
 {"kind":"slot_attachment","slot":"body","keys":[{"time":0,"attachment":"body"}]},
 {"kind":"slot_color","slot":"body","keys":[{"time":0,"color":{"r":1,"g":1,"b":1,"a":1},"interpolation":"linear"}]},
 {"kind":"deform","slot":"body","attachment":"body_mesh","keys":[{"time":0,"offset_count":8,"interpolation":"linear"}]},
 {"kind":"draw_order","keys":[{"time":0,"slots":["body","arm_l"]}]},
 {"kind":"event","keys":[{"time":0.25,"ordinal":0,"event":"footstep","int":7,"string":"editor_left"}]}]}
```

The `arm_l` lane above is what the fixture returns; the other lanes show the shape
of each kind.

- Lane identity uses the selector vocabulary of `timeline_key_selectors_arg`
  (`src/editor/agent_handlers_editing.cpp:801`) and each key uses the argument names
  of the matching `set_*` operation. Optional event fields (`int`, `float`,
  `string`, `audio_path`, `volume`, `balance`) appear only when set.
- Rotate `angle` is `timeline.setup_rotation + key.angle`. `interpolation` is
  `"linear"`, `"stepped"` or `[cx1,cy1,cx2,cy2]`.
- Lanes appear in this order: transform (bone order; rotate, translate, scale,
  shear), inherit, slot_attachment, slot_color, deform, draw_order, event.
- `bone` keeps transform and inherit lanes of that bone, `slot` keeps slot lanes,
  `kind` keeps one kind. Deform keys carry `offsets` only with `include_offsets=true`.
- Unknown animation, bone or slot: `not_found`. Unknown `kind`: `invalid_request`.
- State in the description that a lane whose only key sits at time 0 and equals the
  setup pose is not listed, as in the GUI timeline.

**Every listed key must be removable.** `remove_transform_keyframe` gets the lane
with `ensure_transform_timeline_edit(project, *session.runtime_data(), …)` instead
of `find_transform_timeline_edit` (`agent_handlers_editing.cpp:753`), as the other
removal handlers and the GUI (`src/editor/timeline_controller.cpp:291`) do. A time
with no key stays `not_found`, a managed loop boundary stays refused
(`agent_handlers_editing.cpp:250-262`, `:774`), and the smoke's removal cases
(`agent_dispatch_smoke.cpp:2508`, `:2570`, `:3148-3164`) stay green.

**Acceptance:**

- `marrow.agent_headless`: for every animation of `player_idle.marrow`, each key
  `timeline.keys` lists (35 today: 20 transform, and 3 each of slot_attachment,
  slot_color, deform, draw_order, event) is removed by its `remove_*` operation
  using the lane identity and time as listed, then undone. The fixture has no
  inherit lane, so the test adds a key with `set_inherit_keyframe` and removes it
  the same way. No key on the fixture is refused today for a deliberate reason; if
  one is after the fix, the test names the key and the reason instead of skipping it.
- `marrow.agent_headless`: on `player_idle.marrow`, `bones.describe` returns 16
  bones, `spine` has parent `root`, `y` 50, and `transform_source` has rotation 30,
  `scale_x` 1.3. `timeline.keys` for `idle`, `bone=arm_l` returns the two rotate keys
  shown above. After dispatching `set_transform` on `transform_source` (setup
  rotation 30) with `angle` 45 at time 0.5, `timeline.keys` reports 45, not 15.
  Filters and the three error codes are covered.
- `marrow.cli`: `marrow bones.describe <copy>` and
  `marrow timeline.keys <copy> animation=idle bone=arm_l` return the same values.
- `marrow.agent_dispatch_smoke`, `marrow.registry_claims` and
  `marrow.operation_schemas` pass with 68 operations.

## M3 — Atomic batches: session edit group and `batch`

**Files:** `include/marrow/editor/session.hpp`, `src/editor/session.cpp`;
`src/editor/agent_dispatch.cpp`; new `src/editor/agent_handlers_batch.cpp`;
`agent_timeline_keys.cpp` (difference of two key listings); the checklist;
`src/tests/agent_headless_tests.cpp`.

**Session.** Add `begin_edit_group()`, `end_edit_group(bool keep, std::string label)`
and `edit_group_active()`.

- `begin` refuses when there is no project, a transaction is active or a group is
  active. It captures one history snapshot (`capture_history`, `session.cpp:1167`).
  While a group is active `commit` records no history entry (it is the only caller of
  `push_history`, `session.cpp:1569`), so both stacks stay as they were and nothing
  inside the group can merge into, or evict, an older entry.
- `end(keep=false)` restores the captured snapshot through `apply_history`.
- `end(keep=true)`: if the project or preview differs from the captured snapshot,
  pushes one entry (captured snapshot → now, `label`, not mergeable), which clears
  redo as any new edit does. If nothing differs, both stacks are left alone.
- Whatever refuses to run during a transaction because it uses the stacks or replaces
  the project (undo, redo, save, reload and the like) refuses during a group too.
- `project_revision` only ever grows, as with undo.

**Commit cost.** Most of an edit's time is `serialize_project`: 69% of samples in the
default build, 85% in Release. A commit runs it four times. The project does not
change after `requested_after` is captured (`session.cpp:1458`), so `after` (`:1568`)
can be `requested_after` with the current preview state, and the dirty flag (`:1571`)
can compare that string. Confirm that and do it; do not build a cache. Before, one
session of `set_transform` spread over 8 bones took 6.3 s for 300 and 12.6 s for 500
in the default build, 1.0 s and 2.3 s in Release (a scratch program, not kept).

**Dispatcher.** Split `dispatch` (`agent_dispatch.cpp:1018-1075`) into the part that
runs one command and the part that appends the activity entry, so `batch` can run
sub-commands without logging each. Registry row:
`{"batch", "edit", true, false, true, true, &handle_batch_operation}`.

Request: `{"op":"batch","args":{"commands":[{"op":"…","args":{…}}, …],"dry_run":false,"label":"…"}}`.

- Checked before anything is applied: `commands` is an array of 1 to 2000 objects;
  each `op` is a registered operation of category `edit` other than `batch`, `undo`
  and `redo`; `args` is absent or an object and does not contain `"dry_run": true`.
  Otherwise `invalid_request`, naming the index.
- Then: list keys of every animation, `begin_edit_group`, run the commands in order,
  list keys again and take the difference, then end the group — `keep` only when no
  command failed and `dry_run` is false. End the group on every path, including
  exceptions.
- A sub-command that answers `no_change` is not a failure: record its index in
  `unchanged` and go on. Any other result that is not `ok` stops the batch. Outside
  a batch `no_change` stays the error it is today.
- Success: message `Applied N commands.`, or `Applied K of N commands; M changed
  nothing.`, or for a dry run `Validated N commands; nothing was applied.`

```json
{"dry_run":false,"count":2,"unchanged":[],"project_changed":true,"preview_changed":false,
 "changes":{"animations":[{"name":"idle","before":{"duration":1},"after":{"duration":1.2}}],
            "keys":[{"animation":"idle","kind":"transform","bone":"spine","channel":"rotate","time":0.25,
                     "before":null,"after":{"angle":40,"interpolation":"linear"}}],
            "key_count":1,"truncated":false},
 "results":[{"index":1,"op":"timeline.retime_keyframes","scene_delta":{}}]}
```

  `animations` lists animations added, removed or whose duration changed. `keys`
  lists keys added (`before` null), removed (`after` null) or changed, identified by
  lane and time, at most 64 entries; `key_count` is the full number. Deform values
  are shown as `offset_count` and `interpolation`. `results` holds only the
  sub-commands that returned a non-null `scene_delta`. `project_changed` and
  `preview_changed` compare the serialized project and the preview state after the
  commands with the group's starting snapshot (`HistorySnapshot`,
  `session.cpp:1124`); `end_edit_group` returns both.
- Failure: `ok` false, the failing command's `error.code`, message
  `Command <i> (<op>) failed: <its message> Nothing was applied.`,
  `scene_delta` `{"failed_index":i,"failed_op":"…","count":N}`.
- The label defaults to `Agent batch (N edits)`. One activity entry per batch.

**Two small repairs in the same area:**

- The shell smokes compare the registry count with a literal in 11 places
  (`src/editor/shell_smoke_{graph,timeline,constraints}.cpp`). Remove those literal
  checks and keep the before/after comparisons: `marrow.agent_dispatch_smoke` already
  pins every row by name and flags, and the literals only make each new operation an
  11-line edit. `docs/agent-notes/verification-lessons.md:119` still says 66.
- `remove_transform_keyframe`, `remove_slot_color_keyframe` and
  `remove_attachment_keyframe` refuse a lane's only key the way the event, deform and
  draw-order handlers do: `invalid_request` with a message that says so. Today the
  slot handlers answer `not_found` for a key that exists and the transform handler
  answers `Failed to rebuild runtime`.

**Acceptance** (`marrow.agent_headless`, each on a freshly opened fixture):

- A batch whose third command names a missing bone: `ok` false with that command's
  code; `serialize_project`, `dirty()`, `undo_count`, `redo_count` and the
  `timeline.keys` listing of every animation equal the values before, with one undo
  and one redo entry set up beforehand. The listing is what shows that the runtime
  data was rolled back and not only the project. The redo entry still applies.
- A valid list with `dry_run`: `changes` is populated and the same equalities hold.
- A valid batch of three edits: exactly one more undo entry; one `undo` restores the
  earlier `serialize_project`.
- The same batch again: `ok`, `unchanged` is `[0,1,2]`, `project_changed` false, and
  `undo_count` and `redo_count` are as before it. With one command altered:
  `unchanged` lists the other two, the altered one is applied, one undo entry.
- Two edits to the same key with `merge: true` inside a batch, after an earlier
  mergeable edit outside it: rolling the batch back leaves the earlier edit intact.
- `save`, `undo`, a nested `batch`, a sub-command with `dry_run: true`, an empty
  list and 2001 commands are each refused with the project untouched.
- 100 `set_transform` on distinct bone, channel and time in one batch: `ok`,
  `key_count` 100, 64 entries listed, `truncated` true, one undo entry. A list of 2000
  whose last `op` is unknown is refused for that command, not for its length.
- Each `remove_*` operation on a lane with one key answers `invalid_request`, and the
  key is still listed.
- `changes` for one `set_transform` on `spine` at 0.25 has the entry shown above.
- The dispatch smoke invokes `batch` once with `dry_run` and stays green at 69.

## M4 — Direct writes: `save`, `export_runtime`, backups, socket

**Files:** `include/marrow/editor/agent_dispatch.hpp`;
`src/editor/agent_handlers_management.cpp`; new
`src/editor/project_backup.{hpp,cpp}` (private header, added to `marrow_editor`);
`src/editor/atomic_file_write.cpp`; `src/editor/agent_socket.cpp`;
`src/runtime/json.cpp`; `src/editor/agent_handlers_inspection.cpp`;
`tools/mcp/tools/editing.py` and the regenerated table;
`src/tests/agent_headless_tests.cpp`, `src/tests/agent_socket_tests.cpp`.

- `enum class AgentWritePolicy { Review, DirectInProject }` and a third member
  `AgentWritePolicy write_policy{AgentWritePolicy::Review}` on `AgentCommandContext`
  (`agent_dispatch.hpp:15`). No existing construction site changes.
- **`save` under `Review`:** as today. A `path` argument is refused with `unsupported`,
  because the GUI's approval saves to its own path (`shell_core.cpp:573-582`).
- **`save` under `DirectInProject`:** target is `path` (made absolute) or the
  project's `source_path`. In order: the file name must end in `.marrow`
  (`invalid_request`); the target must be inside the project directory
  (`forbidden_path`, naming both paths); if the target exists, secure its bytes as
  below (`backup_failed` stops here); `session.save(target)` (`save_failed` with the
  save error's text); record the new version. Result: `scene_delta`
  `{"path":"<abs>","backup":"<abs>"|null}`, where `backup` is a file holding the
  bytes the target had before, `requires_review` false and no `review` member.
- **Backups** live in `<target's directory>/.marrow-backups/`, created with a
  `.gitignore` containing `*`, as
  `<stem>.<nnnnnn>.<YYYYMMDDTHHMMSSZ>.<kind>.marrow`, for example
  `player_idle.000042.20261225T101500Z.agent.marrow`. `nnnnnn` is one more than the
  highest number among that stem's backups, so name order is write order whatever
  the clock does; `kind` is `user` or `agent`.
  - Before the write: if the target's bytes equal the newest `agent` copy of that
    stem, the tool wrote them and they are already kept; `backup` is that copy.
    Otherwise the version is not the tool's: copy it to a new `user` backup, which
    is `backup`.
  - After the write: copy the new file to a new `agent` backup. If that copy fails
    the save stands; the next save then sees a file it cannot match and keeps it as
    `user`, which is the safe side.
  - Then keep the newest 20 `agent` and the newest 20 `user` copies of that stem, by
    name order. A `user` copy goes only when 20 newer `user` copies exist.
  - Follow the `_WIN32` pattern at `agent_handlers_management.cpp:11-15` for
    anything platform-specific.
- **File mode.** In `write_file_atomically` (`atomic_file_write.cpp:107-118`, POSIX
  branch) set the temporary's mode with `fchmod` before the rename: the permission
  bits of the destination when it exists, otherwise `0666` masked by the process
  umask. Windows is unchanged.
- **`export_runtime` under `DirectInProject`:** refuse with `forbidden_path` when
  the export directory is outside the project directory, or when the export
  skeleton path equals the project's own skeleton path. Otherwise
  `session.export_runtime` with the binary option; result
  `{"skeleton":"…","binary":"…"|null,"atlases":[…],"textures":[…]}`; errors as
  `export_failed`. Under `Review`: as today.
- `agent.permissions.describe` reports `review_required_for_file_writes` from the
  policy (`agent_handlers_management.cpp:170`).
- Rewrite the two MCP descriptions (`editing.py:772`, `:777`) to state both
  behaviours, add `path` to `save`'s schema, regenerate.
- **Socket:** after sending the parse-error reply (`agent_socket.cpp:489-497`), close
  the connection.
- **JSON nesting limit** (`src/runtime/json.cpp`): the parser recurses once per level
  without a limit, so 4000 nested arrays or objects overflow an 8 MB stack and kill
  the process. The socket parses on a `std::thread`, whose 512 KB stack on macOS holds
  about 200 levels, and an unauthenticated line reaches it. Refuse more than 64 levels
  with an ordinary parse error that gives the position. Check first that no file under
  `assets/` comes near that depth.
- **`compare_runtime_export`** (`agent_handlers_inspection.cpp:199-262`) writes fixed
  names under `/tmp`, so calls that run at once read each other's half-written files: 2
  of 40 failed with 8 at a time. Give each call its own temporary directory and remove
  it on every path. `json_path` and `binary_path` then name deleted files and nothing
  reads them; drop both.

**Acceptance:**

- `marrow.agent_headless`, on a temporary copy of the fixture bundle: with the
  default context `save` leaves the bytes unchanged and queues a review; with
  `DirectInProject` it rewrites the file, `backup` holds the previous bytes, and
  `.marrow-backups/.gitignore` is `*`; a target outside
  the directory, a target reached through a symlink that leaves it (POSIX only),
  and `path=player_idle.mskl` are refused and nothing is created or changed;
  `export_runtime binary=true` writes under `exports/` and lists the files; an
  export directory of `.` is refused.
- The backup property, same test binary: start from the fixture's bytes (U1); 30
  direct saves, each after an edit; a second version U2 written the way the GUI
  writes it, by `EditorSession::save()` from another session with a different edit;
  reopen and do 30 more direct saves. Then a `user` copy equal to U1 and one equal
  to U2 both exist, there are 2 `user` and 20 `agent` copies, and `backup` of the
  save right after U2 is the U2 copy.
- File mode (POSIX): a project at 0644 is 0644 after a direct save, one at 0640
  stays 0640, and a Save As to a new name inside the directory gets `0666` masked by
  the umask.
- `marrow.agent_socket_transport`: a client sending
  `POST / HTTP/1.1\r\nHost: x\r\n\r\n{"op":"agent.pause"}\n` receives one parse-error
  line and then end-of-stream, and `control.paused` stays false after draining. A
  `{"op":"save"}` sent over the socket to a session on a temporary copy returns a
  review and leaves the file's bytes unchanged.
- The same socket test: a line of 100,000 `[` gets one parse-error line and the server
  still answers the next client. `marrow.runtime_unit`: 64 levels parse, 65 are
  refused, for arrays, objects and a mix.
- `marrow.cli`: 8 `compare_runtime_export` processes at once, repeated 5 times, all exit
  0, and nothing is left behind in the temporary directory.
- `marrow.agent_dispatch_smoke` passes with no assertion edited: the C ABI context
  keeps `Review`, so `:4477-4487` and the file-unchanged checks after them still hold.

## M5 — CLI edits: single operations, `run`, `save`, `export_runtime`

**Files:** `src/cli/`; new `src/editor/project_lock.{hpp,cpp}` (private header,
added to `marrow_editor`); `src/tests/agent_headless_tests.cpp`;
`tools/tests/test_marrow_cli.py`.

Replace M1's `unsupported` refusal with the routing table, the lock and the save
sequence in the CLI contract. The check of argument names uses the schema table's
top-level `properties`; it covers every name the handlers read except the undocumented
alias `spacingMode`.

**Project lock.** `.marrow-backups/<project file name>.lock` beside the project,
in the directory M4 creates (same helper, same `.gitignore`). The file is empty and
is never deleted, so every process locks the same inode. POSIX: `open` then
`flock(LOCK_EX | LOCK_NB)`. Windows: `CreateFileW` then `LockFileEx` with
`LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY`. One call that retries until a
deadline and returns a handle whose destructor unlocks; the CLI keeps it for the
life of the process. Failing to create the directory or the file is `lock_failed`.

**Edge cases:** `--lock-wait` above one day is a usage error, so the deadline cannot
overflow; errors the CLI raises for `run` carry the `category` and `mutating` that
`marrow help run` prints (today they say `mutating` false);
`run` input that is neither an object nor an array, or unreadable;
`--dry-run` on a read; a save that fails after a successful batch; the three
outcomes of a successful batch in the contract; `marrow batch <project> commands=[…]`
is dispatched as given, not wrapped again, and `--dry-run` sets its `dry_run`. A
batch of 2000 commands holds the lock for about a minute, longer than other writers
wait; they exit 1 with `project_busy` and can be run again.

**Acceptance** (`marrow.cli`, on the temporary copy):

- `marrow set_transform <copy> animation=idle bone=spine channel=rotate time=0.25 angle=40 --dry-run`
  exits 0, `changes.keys` has the key with `after.angle` 40, the file's bytes are
  unchanged and no `.marrow-backups` exists.
- Without `--dry-run`: exit 0, `saved.path` is the copy, `saved.backup` exists and
  holds the original bytes. A new process running
  `marrow timeline.keys <copy> animation=idle bone=spine` reports angle 40 at 0.25.
- `marrow run <copy> cmds.json` with a second command naming a missing bone exits 1;
  the file's bytes and the backup count are unchanged. A valid two-command file
  exits 0 and both keys read back.
- `marrow parameter.set <copy of parameter_face_basic.marrow> id=mouth.open value=0.5`
  (copied with its `.mskl` and `.matl`) exits 1 with `no_persistent_change`, and the
  copy's bytes are unchanged. Repeating the `set_transform` above exits 0 with
  `unchanged` `[0]` and `"saved":null`, and adds no backup.
- Eight `marrow set_transform <copy> animation=idle bone=spine channel=rotate`
  processes started at once, at times 0.1, 0.2, 0.3, 0.4, 0.6, 0.7, 0.8 and 0.9, each
  with its own angle, all exit 0, and `timeline.keys` then lists all eight keys with
  those angles.
- `marrow.agent_headless`: while one lock handle is held, a second acquire with a
  200 ms deadline fails; after the first is released it succeeds.
- `marrow.cli` (POSIX; the script holds the lock with `fcntl.flock`):
  `marrow set_transform … --lock-wait 0` exits 1 with `project_busy` and the copy's
  bytes are unchanged, while `marrow timeline.keys` and the same edit with
  `--dry-run` exit 0.
- `marrow save <copy> path=<a directory outside the copy>/x.marrow` exits 1 with
  `forbidden_path` and creates nothing there. `marrow export_runtime <copy> binary=true`
  exits 0 and the listed files exist.
- `marrow import.spine_json <copy> input=<spine_import_sample.json copied beside it> output=<beside it>/x.mskl`
  exits 1 with `review_required` and creates no file; with `--dry-run` it exits 0
  and `scene_delta.dry_run` is true. `marrow agent.pause <copy>` and
  `marrow undo <copy>` exit 1 with `needs_running_editor`.
  `marrow set_transform <copy> … dry_run=true` exits 2.
- Exit 2 with the file's bytes unchanged, each naming the offending member:
  `marrow set_transform <copy> … angel=40`; `marrow bones.describe <copy> bone=spine`; a
  `run` file with `"dryrun":true`; a `run` file whose second command has an argument
  its operation does not take (the message has the index 1).

## M5b — Mistakes that still answer success

Found while checking M5; both make an agent believe in an edit it did not get.

- The CLI checks argument values against the operation's schema, as the contract says. The
  schemas are the ones `marrow help <operation>` prints; the MCP client enforces them
  already.
- `set_transform` fills a missing `x` or `y` of a new key with 0, so `channel=scale x=1.5`
  flattens the bone. A component left out of a new key keeps the value the animation has at
  that time, or the setup value where the channel has no keys, which is what adding a key in
  the editor does. On an existing key it stays as it is, as today. With neither `x` nor `y`,
  or with a component of the other kind (`angle` on translate, `x` on rotate), the operation
  refuses with `invalid_request`. Its own `dry_run` reports the values the key would get.
- `time` has a minimum of 0 in the schema of every operation that creates a key. A key at a
  negative time loads, but no `timeline.*` operation can select it. The `remove_*` operations
  still take one, so that an existing key can go.

## M6 — `render`, the final check, and the docs

**Files:** `src/cli/` (`render.cpp` for everything platform-neutral,
`offscreen_metal.mm`, `offscreen_unsupported.cpp`); move `src/tests/gpu_readback.hpp`,
`gpu_readback_metal.mm` and `gpu_readback_gl.cpp` to `src/renderer/` under namespace
`marrow::renderer::internal`, updating `src/tests/gpu_parity_smoke.cpp` and
`CMakeLists.txt:1082-1115`; `CMakeLists.txt` (`marrow` links `marrow_renderer_commands`
everywhere and, on Apple, `marrow_renderer_core`, with `SOKOL_METAL` and `-fobjc-arc`
on the `.mm`); docs.

`marrow render <project> [animation=<name>] [times=[…]] [size=512] [skins=[…]]
[background="#808890"] [bones=true] [frame=[cx,cy,extent]] [out=<dir>]`

- Render reads the session directly; it is not an edit and not a registry operation.
  All of it lives in the `marrow` target, which takes `src/editor` and `src/renderer`
  as private include directories the way `marrow_agent_socket_tests` does
  (`CMakeLists.txt:743-751`). `marrow_editor` must not gain a GPU dependency:
  `marrow.renderer_link_boundary` (`CMakeLists.txt:1231`) checks binaries that link it.
- `frame` is the centre and side length of the square view, in world units.
- Without `animation`: the setup pose, one image (`select_setup_pose`). With it:
  `select_animation`, `set_loop(false)`, then `seek(t)` per time
  (`session.hpp:232-244`); the pose depends only on `t` (`refresh_pose`,
  `session.cpp:941`). `times` defaults to `0, d/4, d/2, 3d/4` for duration `d`
  (just `0` when `d` is 0); at most 64; each within `[0, d]`. `size` 64 to 2048.
  `skins` goes through `set_preview_skins`; the default is the project's preview skins.
- Two passes. First prepare the scene for every time
  (`prepare_setup_pose_scene` with the first atlas, as the viewport does,
  `shell_viewport.cpp:2065`, `:416-430`) and take the union of the drawn bounds,
  plus every bone origin when `bones=true`. The frame is the square around that
  union with a 10% margin; `frame` overrides it. Then draw every time with that one
  frame, using the orthographic form of `shell_viewport.cpp:376-411`.
- Platform seam: one function that takes the prepared scenes, projection, atlas
  image, size and clear colour and returns top-left RGBA buffers or an error.
  Apple: `MTLCreateSystemDefaultDevice` (nil → `render_unavailable`), `sg_setup`
  with RGBA8 / depth-stencil / sample count 1, an offscreen colour and depth target,
  `make_sokol_scene_renderer` and `create_scene_resources` as in `viewport_renderer.cpp:141-161`,
  `read_sokol_rgba8_image`, `sg_shutdown`. Keep device setup and the per-pose draw
  in separate functions. Elsewhere: return `render_unsupported`,
  "render is not supported on this platform yet", before doing any work.
  Reference that ran today: a scratch program, not kept
  (BGRA8 with a hand-written blit; use RGBA8 and the repository readback instead).
- An atlas image that did not load from its file is an error (`atlas_image_missing`,
  naming the path), not a white render. A project with no atlas is refused.
- Bone overlay, on the RGBA buffer after readback: a 2 px line from each bone's world
  origin to its parent's and a 5 px square at each origin
  (`preview_skeleton()->bone_world_transforms()`).
- Files: `<out>/<animation>_<NN>_t<seconds, 3 decimals>.png`, or `setup.png`,
  written with `write_rgba_png` (`src/editor/atlas_packer.hpp:34`). Characters of the
  animation name outside `[A-Za-z0-9_-]` become `_`. Default `out` is a new directory
  under `std::filesystem::temp_directory_path() / "marrow-render"`, unique per run.
- Result: `{"animation":"idle","duration":1,"size":512,"frame":[cx,cy,extent],
  "images":[{"time":0.25,"path":"<abs>"}]}` in `scene_delta`, `op` `render`.

**Docs:** new `docs/root1/cli.md` (the contract above, one worked example, the save,
backup and lock rules, and, stated plainly near the top, that the project must be
closed in the editor before the CLI edits it: the editor does not reload a changed
`.marrow` and its next save overwrites the CLI's work, until phase 2); `AGENTS.md` (a `src/cli` row, the binary under Build and test, a
Where-to-look row); `docs/agent-notes/known-limitations.md` L-G3 (offscreen Metal
works on this host; say when it was measured); a CLI line in
`docs/agent-notes/validation.md`; in `docs/root1/agent-control.md` under Security,
that the CLI writes directly inside the project directory and the same
close-the-project warning, and its operation list brought up to date (it still counts
49). `cli.md` also says that the default build is unoptimized and that
`-DCMAKE_BUILD_TYPE=Release` makes long batches about 5 times faster.

**Acceptance:**

- With `-DMARROW_ENABLE_DISPLAY_TESTS=ON` in a throwaway build directory,
  `marrow_gpu_parity_smoke` still builds.
- `marrow render assets/fixtures/player_idle.marrow animation=idle times=[0,0.5] bones=true`
  writes two PNGs; look at them: the body and arm are fully inside the frame in
  both, and bone lines are visible.
- Renaming the copy's `player_fixture.png` makes `render` exit 1 with
  `atlas_image_missing`.
- The final check below passes, and `marrow.cli` runs it.

## Final check

`tools/tests/test_marrow_cli.py` ends with this sequence, using only `marrow`
commands. `<tmp>/project/` holds a fresh copy of the `player_idle` bundle and
`<copy>` is the `.marrow` in it. `F` is the `frame` printed by the first render.

1. `marrow bones.describe <copy>` — `spine` has parent `root`.
2. `marrow timeline.keys <copy> animation=idle bone=spine` — no rotate key at 0.25.
3. `marrow render <copy> animation=idle times=[0.25] out=<tmp>/before`, and again
   with `frame=F out=<tmp>/before2` — the two PNGs are byte-identical.
4. `marrow set_transform <copy> animation=idle bone=spine channel=rotate time=0.25 angle=40`
   — exit 0, `saved.backup` exists.
5. `marrow render <copy> animation=idle times=[0.25] frame=F out=<tmp>/after` — the
   PNG differs from the one in `before`.
6. `marrow timeline.keys <copy> animation=idle bone=spine` in a new process — angle
   40 at 0.25.
7. `marrow save <copy> path=<tmp>/elsewhere/x.marrow` — exit 1, `forbidden_path`,
   nothing created there.

When `render` answers `render_unsupported` (not on macOS) or `render_unavailable`,
the script prints `SKIP render: <message>`, skips steps 3 and 5 and still runs the
rest. `render_unsupported` on macOS is a failure.

## M7 — What the first user tripped over

On 2026-12-25 an agent that knew only `docs/root1/cli.md` and `marrow help` made a
2-second animation on the Spine owl, moved its blink and went back to the version before:
89 commands, 2 of them refused, each put right from its message. These are the places where
it was misled or had to work around the tool.

1. **`timeline.retime_keyframes` answers success for another move than the one asked for.**
   `snap` defaults to true, which nothing in `help` says, so `delta=0.3` moved the keys by
   0.2967. And a delta that runs into the next key is shortened: on the fixture's spine
   rotate lane, `delta=0.7` for the key at 0 leaves it at 0.499, 1 ms before the next one.
   - `snap` defaults to false, as it does in `timeline.scale_key_times`.
   - A move that would have to be shortened is refused with `invalid_request`; the message
     says how far the keys can go. Dragging in the editor keeps its clamping.
   - The schema gives the defaults of `snap` and `frames_per_second`.
2. **`set_transform` cannot set the easing**, so every key was addressed twice. It takes
   `interpolation`, in the forms of `timeline.set_interpolation` and with the same effect on
   the key. What `timeline.keys` prints for a key can then be passed back.
3. **A batch repeats its input.** 85 commands answered 23 KB, 16 KB of it `results`.
   `results` is left out of batches of more than 20 commands, and `help` says so. Within
   it, the `dry_run` member of a command's own answer goes: it said false inside a dry run.
4. **`help set_transform` does not say what the numbers mean.** Angles grow
   counter-clockwise, with y pointing up. `x` and `y` are for translate the position in the
   parent's axes, setup position included, as `bones.describe` prints it; for scale factors;
   for shear degrees.
5. **Which way a bone points on screen has to be worked out.** `bones.describe` adds the
   setup pose in world space: origin and rotation, in the coordinates of `render`'s `frame`.
6. **Loop synchronization.** `timeline.keys` marks a lane that is kept closed.
   `timeline.set_loop_sync` reports its keys in the units and number format of
   `timeline.keys`; it gave the head's angle as 0 where that says -90.
7. **An error in a one-line file quotes the whole file**, and as many spaces before the
   caret. The excerpt keeps at most about 120 characters around the place.
8. **`render` makes the caller look at every image.** `sheet=true` also writes one image
   with all poses in reading order, and the result names it. Up to 64 `times`.
9. **`cli.md`:** a part that is drawn although the rig hides it, such as closed eyelids, can
   be hidden with an `attachment=null` key at time 0; the backup directory also holds each
   version a save has just written; in a dry run `project_changed` means that it would
   change; the sheet.

For phase 2, not now: `diff` between two versions of a project, `restore` that takes the
lock, and default `render` times at the animation's own keys. The first two are the steps
the test had to script.

## Progress

- M1 — done. After any change to a Python tool schema run
  `python3 tools/mcp/export_operation_schemas.py`.
- M2 — done.
- M3 — done.
- M4 — done. `project_changed_on_disk` comes from the direct `save` itself: the session
  keeps the text it last read or wrote (`EditorSession::project_file_text`), and the
  check is repeated as part of the replacement. Where the system can swap two files
  (macOS, Linux) the file that comes out is compared once more and put back if it is not
  the loaded one, so a write in the last moment is not lost either; on Windows that
  moment remains.
- M5 — done.
- M5b — done. `src/cli/argument_check.cpp` checks arguments against what `marrow help
  <operation>` prints. `python3 tools/mcp/export_operation_schemas.py` refuses a schema that
  uses a keyword the check does not know.
- M7 — done. In 1 the refusal is the operation's; `retime_keyframes` itself
  still clamps for the editor. `set_slot_color_keyframe` and `set_deform_keyframe` take the
  named easings of point 2 as well. In 8 a sheet wider than 4096 pixels is refused, and the
  message names the largest `size` that fits.
- M6 — done. The final check is `MarrowWorkflowTests` in `tools/tests/test_marrow_cli.py`.
  What the schema of `render` cannot say is refused in `src/cli/render.cpp` with exit 1.
  Drawing showed that clip masks were painted over the art as white polygons, which is
  fixed (`src/renderer/sokol_scene_renderer.cpp`), and three older faults that are not:
  L-E17 to L-E19 in `docs/agent-notes/known-limitations.md`.
