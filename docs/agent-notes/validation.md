# Validation commands

The focused command for each area, with what it covers. `ctest` already runs most
of the smokes; use these to run one directly or with different inputs. Paths
assume the default `build/` directory. Set `MARROW_CONFIG_HOME` to a scratch
directory when running a shell binary by hand, so it does not touch your own
editor settings.

## Configure, build and CTest

- Configure: `cmake -S . -B build`
- Build: `cmake --build build`
- Shared shell Phase 2: `cmake -S . -B build-sentinel -DCMAKE_EXPORT_COMPILE_COMMANDS=ON`, `cmake --build build-sentinel -j 6`, then `ctest --test-dir build-sentinel --output-on-failure`; focused real-ImGui coverage is CTest `marrow.shell_frame_contract`.
- Product-only check: `cmake -S . -B build-phase2-product -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Debug -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DMARROW_ENABLE_DISPLAY_TESTS=OFF`, then `cmake --build build-phase2-product --target marrow_editor_shell -j 6`. On macOS/Linux with Makefiles/Ninja, verify artifacts using `python3 tools/tests/check_shell_build_boundary.py --build-dir build-phase2-product --testing off --nm nm`; use `--build-dir build-sentinel --testing on` for the test-enabled build.
- Vendored dependency/hash/patch verification: `cmake --build build --target marrow_verify_third_party`
- Constraint warning check: `cmake --build build --target marrow_constraint_warning_check`
- Documentation build (requires Doxygen on `PATH`): `cmake --build build --target marrow_docs`
- Focused CTest guardrail discovery: `ctest --test-dir build -N`
- Focused CTest guardrail: `ctest --test-dir build --output-on-failure`
- Runtime-labeled CTest guardrail: `ctest --test-dir build --output-on-failure -L runtime`
- Editor-labeled CTest guardrail: `ctest --test-dir build --output-on-failure -L editor`
- Renderer CPU/GPU link-boundary guard: `ctest --test-dir build --output-on-failure -R marrow.renderer_link_boundary`
- Documented registry totals agree with the registry itself -- present-tense
  claims in `AGENTS.md`, the live agent notes and three `docs/root1` documents are
  compared against a count **computed from** `src/editor/agent_dispatch.cpp`, never
  a literal, and the historical `64` residue is pinned by count in every
  document/literal pair including the zeros: `python3 tools/docs/check_registry_claims.py .`

## Unit and model tests

- SDL/Sokol window seam unit tests: `./build/marrow_windowing_tests`
- SDL pen/pressure unit tests: `./build/marrow_pen_input_tests`
- Cross-platform preference path, atomic-write, fixed curve-preset constant, preset-token, shell preference-session, and recent-project list-algebra tests (canonicalization, MRU ordering, de-duplication, eviction at the bound, `normalize` idempotence, and the measured macOS case boundary): `./build/marrow_preference_tests`
- Agent loopback/partial-I/O/repeated-lifecycle transport tests: `./build/marrow_agent_socket_tests`
- Sokol ImGui setup/frame/shutdown lifecycle probe: `./build/marrow_sokol_imgui_runtime_probe`
- Typed transient entity selection model: `./build/marrow_selection_tests`
- Viewport interaction data-kernel tests: `./build/marrow_viewport_interaction_tests`
- Timeline data-model and authoring-boundary tests, including MAR-185's UI-free
  clipboard animation cascade (rename remaps `Clipboard::animation_name` and
  re-enables Paste, delete clears it, an unrelated animation changes nothing):
  `./build/marrow_timeline_model_tests`
- Timeline scalar-graph projection/geometry/view/drag-math tests: `./build/marrow_timeline_graph_model_tests`
- Runtime math unit tests: `./build/marrow_unit_tests`
- Skin, transform mix and bone length rules: `./build/marrow_rig_rule_tests`; also registered as CTest `marrow.rig_rules`.

## Project smoke

- Editor project authoring smoke including `offset_keyframe_scalars` and MAR-184's
  stepped inherit overlays (schema round trip, all five modes, the five parser
  rejections, the curve rejection, the `ensure` accessor, base-backed /
  project-only / empty materialization, the merge primitive's four rejections and
  all three collision arms, and `.mskl`/`.mbin` export equivalence -- P1-P13),
  and MAR-185's inherit EDITING parity (the editable dopesheet row and its
  selector, all five modes through the merge primitive, the same-time obligation
  by rejection and by paste collapse, removal down to the one-key floor proved
  through the export, six rejections each asserted on their message and each
  leaving `serialize_project()` byte-identical, retime apply and clamp proved on
  the stored time after a real reload, a scale rejection naming the inherit lane
  and a legal scale exact to 1e-12, duration auto-grow, and the rename/delete
  overlay cascade -- P1-P9, U1-U2):
  `./build/marrow_project_smoke assets/fixtures/player_idle.marrow`
- MAR-186's structured project diagnostics: `player_idle.marrow` is issue-free
  and collection moves none of a session's seven observable values; all seven
  orphan overlay families are reported by identity with their typed family; the
  animation-name authority is the `animation_edits` fold rather than the
  materialized skeleton; identity is position-independent, stable across two
  collections, and survives a real save/LOAD round trip that resurrects the
  phantom animation; the weight predicate is the canonicalizer's own bit-exact
  fixed point; stale preview references, the orphan-weight-target supersession,
  the escaping collision, the typed targets replayed through
  `SelectionSet::replace`, the asymmetric severity counts, the dirty session's
  `project.unsaved_changes`, and the `std::nullopt` for a session with no
  project (G0-G12):
  `./build/marrow_project_smoke assets/fixtures/player_idle.marrow`
- MAR-187's Problems view and safe fixes: an issue-free project yields an empty
  view and moves none of a session's seven observable values; a report whose
  LOWEST identity is a Warning still groups Error first; an empty group is
  omitted; the view's counts are the collector's under all three filters; a row
  identity survives an insertion that sorts before it; a removed target plans no
  selection; all seven `DiagnosticCode` values plan a typed target read BY NAME;
  the refresh key is BOTH revisions, proved through a runtime-only
  `adopt_runtime_sources`; the orphan-overlay repair removes ONE record,
  including siblings differing only by transform channel, deform attachment or
  bone; a weight repair fixes one vertex; the preview repairs write the
  substituted value and keep a resolvable duplicate; exactly three of a
  74-string corpus are allowlisted; three rejection arms each name their cause;
  and a fresh open repairs nothing (V0-V8, X1-X9):
  `./build/marrow_project_smoke assets/fixtures/player_idle.marrow`
- `marrow_project_smoke` asserts only what the project it is pointed at actually contains. The viewport debug-overlay gate keys on whether the document authors `editor.viewport.debug_overlay` (round-tripping it value for value when present, asserting the `DebugOverlaySettings` defaults when absent, plus an alternating-pattern round trip that catches two toggles wired to each other's key — which an all-`true` fixture cannot), and the `player_idle`-specific editing suites run only for a project carrying their markers (bones `spine`/`arm_l`, animations `attack`/`aim`, skin `mesh_base`). A project matching NONE of them prints a named skip and still runs the shape and export checks; a project matching SOME of them ABORTS, because a partial match is a corrupted fixture rather than a project to skip
- Constraint parameter model-layer coverage (eleven IK/physics fields at their boundaries through save -> LOAD -> materialize, the three-layer refusal of an out-of-range physics value, the deliberate `softness < 0` compatibility case, and `.mskl`/`.mbin` agreement after `.mbin` v2's float32 narrowing): `./build/marrow_project_smoke assets/fixtures/player_idle.marrow`
- Atomic project save, cross-directory Save As rebasing, history rebasing, session `create`/`close`, and failure-safe runtime-source adoption (S1-S10): `./build/marrow_project_smoke assets/fixtures/player_idle.marrow`
- MAR-188's typed PSD provenance and the sixth rebase family: a pre-MAR-188
  project gains nothing and serialises byte-identically (a compatibility WITNESS,
  green before the story and with no story-owned inversion -- never read it as
  vindication); provenance round-trips through the TYPED STRUCT rather than
  through `preserved_root`, which already carried the key verbatim before this
  story and makes any text-level assertion pass on unmodified code; an in-memory
  edit beats the preserved copy; clearing at either level removes the key rather
  than writing `{}`; eleven malformed documents are each refused by message AND
  JSON path while an unrelated project's serialization stays byte-identical; and
  Save As rebases BOTH provenance paths by name -- relative into a parent
  directory, absolute into a sibling, an already-absolute path byte-identical --
  each resolving to the same absolute file as before (P1-P8):
  `./build/marrow_project_smoke assets/fixtures/player_idle.marrow`
- MAR-191's severity-assignment register, the evidence MAR-186 raised, MAR-187
  re-recorded, and both deferred to MAR-191 by name: `check_invariants` recomputes
  its error/warning tallies from the same `issue.severity` values it compares
  against, so a MISASSIGNMENT moves both sides together and no counting case can
  see it. The population is CLOSED rather than sampled -- `make_issue` has exactly
  seven call sites and `diagnostics.cpp:75` is the only severity write in
  `src/editor/`, so the seven literals at `:203, :456, :504, :544, :596, :629,
  :764` are every severity assignment there is. Each was flipped to its opposite,
  rebuilt with objects deleted, run, and restored under a byte `cmp` naming two
  absolute paths; all seven redden -- at MAR-186 `G1`, `G9(e)`, `G8`, `G7`,
  `G9(a)`, `G10 (pure)` and `G10 (dirty session)` respectively -- each on a
  severity or a count clause and none on a message clause. `PreviewStaleSkin`
  (`:629`) is the one worth reading twice: it has NO per-issue severity detector
  and reddens only through G10's aggregate, which the fixture makes asymmetric on
  purpose -- covered, but one fixture edit away from ceasing to be. The register
  measures the FIRST detector by run order and cannot enumerate over-determination,
  because the smoke aborts at its first failure:
  `./build/marrow_project_smoke assets/fixtures/player_idle.marrow`
- Editor project load + undo/redo validation: `./build/marrow_project_smoke assets/fixtures/player_idle.marrow`
- Editor project creation validation: `./build/marrow_project_smoke --create /tmp/player_idle.marrow`
- Editor runtime export validation for transform, deform, draw-order, event, and constraint edits: `./build/marrow_project_smoke assets/fixtures/player_idle.marrow --export-runtime /tmp/player_idle_project_export.mskl`
- Editor runtime asset bundle export validation with optional binary output: `./build/marrow_project_smoke assets/fixtures/player_idle.marrow --export-runtime /tmp/player_idle_project_export.mskl --export-binary /tmp/player_idle_project_export.mbin`
- Editor atlas packer validation from 24 individual sprite PNGs through runtime and renderer load: `./build/marrow_atlas_packer_smoke`
- Atlas-pack fixture project export validation: `./build/marrow_project_smoke assets/fixtures/atlas_pack_smoke/atlas_pack_project.marrow --export-runtime /tmp/atlas_pack_project_export.mskl`
- Project-export weighted mesh, FFD, and constraint round-trip validation: `./build/marrow_project_smoke assets/fixtures/player_idle.marrow --export-runtime /tmp/player_idle_project_export.mskl`
- End-to-end sample project export/load validation: `./build/marrow_project_smoke assets/fixtures/player_idle.marrow --export-runtime /tmp/player_idle_project_export.mskl --export-binary /tmp/player_idle_project_export.mbin`
- End-to-end exported project JSON vs binary comparison: `./build/marrow_inspect --compare /tmp/player_idle_project_export.mbin /tmp/player_idle_project_export.mskl`
- End-to-end exported project render validation: `./build/marrow_renderer_sample /tmp/player_idle_project_export.mskl /tmp/player_idle.matl`
- Exported JSON vs binary project bundle comparison: `./build/marrow_inspect --compare /tmp/player_idle_project_export.mbin /tmp/player_idle_project_export.mskl`
- Parameter project/runtime/preview/export validation: `./build/marrow_parameter_project_smoke assets/fixtures/parameter_face_basic.marrow`
- Parameter JSON vs binary comparison: `./build/marrow_inspect --compare /tmp/marrow_parameter_face_basic.mbin /tmp/marrow_parameter_face_basic.mskl`

## Editor shell

- Headless authoring scenarios now run in `marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 5` (BUILD_TESTING only). Product `marrow_editor_shell --auto-close N` uses the real display path on every platform. Phase 2 evidence and qualification limits: `docs/superpowers/plans/2026-09-12-shared-shell-frame.md`.
- Frame wiring guard: `cmake --build build-sentinel --target marrow_frame_body_check`; mutation tests: `python3 tools/tests/test_shell_frame_boundary.py -v` (also CTest `marrow.shell_frame_boundary`). This verifies shared delegation, not two copied window lists.
- Headless editor shell smoke including the graph drag scenario and actual-frame drags: `./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 2`
- Editor shell smoke validation for viewport FBO/docking/bone picking, onion skinning, independent debug overlay toggles (bones, IK, path, physics, mesh wireframe, bounds), the runtime performance HUD overlay, timeline, clip-duration live editing/queue boundary/clamp/reject, draw-order, event, state-preview, attachment-local multi-vertex FFD auto-key, shared world-grid/local-angle/absolute-scale transform snapping, FFD world-grid/magnetic-vertex snapping, live Alt/Cmd/Ctrl modifiers, deform, brush-based mesh weight painting with Paint/Erase/Smooth/Replace, the active-vertex numeric influence table, selected-scope Normalize, setup-pose Rebind and the candidate-bone checklist with deterministic automatic weight Generate, transient preview playback speed, constraint authoring preview, the constraint rename/delete lifecycle, the eleven IK/physics constraint parameter widgets located by a real mouse through `HoveredId` with per-drag undo granularity and a Ctrl+click clamp, MAR-178's Rename.../Delete... buttons and their modals driven end to end by that same mouse (see **Headless Frame Smoke Notes** before writing another such scenario), and runtime asset hot-reload: `./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 2`
- Parameter Modeling shell validation: `./build/marrow_editor_shell_smoke --project assets/fixtures/parameter_face_basic.marrow --auto-close 2`
- Shell hot-reload failure coherence and save-failure preservation (C2, C3): `./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 2`
- Core File path workflows -- New/Open/Save/Save As through the dependency-free ImGui path modal, path-resolution rules, failed-Open and failed-Save-As shell preservation, `Ctrl+S` under the text-input guard, the mouse-driven File menu, and the deferred-action wiring of the smoke's own frame body (C4-C11): `./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 2`
- Unified dirty-session intent: the Save/Discard/Cancel machine in front of New/Open/Reload/Quit/OS-close, save failure, save-path cancellation, repeated requests, modal close, and the mouse-driven prompt including the File > Quit item (C12-C19): `MARROW_CONFIG_HOME=/tmp/mar182-cfg ./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 2`
- Recent projects: canonicalization, MRU ordering, de-duplication, eviction at the
  bound, missing-entry visibility, Remove/Clear Missing, the dirty-gated Recent
  open, failed-action preservation, and the Save As path's report of a failed
  settings write (C20-C25):
  `MARROW_CONFIG_HOME=/tmp/mar183-cfg ./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 2`
- Inherit timeline editing in the shell -- sampled Add at the playhead, in-place
  replace, typed copy/paste, exact-playhead Remove, a bit-identical cancelled
  retime, the single-lane paste remap onto the selected row, and the GUI rename
  clipboard cascade (S1-S7), plus the actual-frame
  case that locates the `Mode` combo with a real mouse and clicks through its
  popup (F1): `MARROW_CONFIG_HOME=/tmp/mar185-cfg ./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 2`
- MAR-187's Problems router in the shell -- timeline/weight/preview activation,
  a removed target leaving the previous selection standing, a fix through the
  shell path clearing the vanished row, and ten idle refreshes running zero
  collections (S1-S6), plus the actual-frame case that locates the severity
  filter and a row's Fix button with a real mouse and clicks it (F1):
  `MARROW_CONFIG_HOME=/tmp/mar187-cfg ./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 2`
- Editor shell launch: `./build/marrow_editor_shell`
- macOS launch-focus regression check: `./build/marrow_editor_shell --verify-launch-focus`
- Native macOS launch-focus note: sandboxed SDL/AppKit startup can stall after `com.apple.hiservices-xpcservice` LaunchServices/XPC errors; use an interactive macOS session to visually confirm that `./build/marrow_editor_shell --project assets/fixtures/player_idle.marrow` comes to the front and appears in Cmd+Tab.
- MAR-182 window-close veto (MANUAL, not reachable from any headless test): `shell_main.cpp`'s two lines of loop glue -- the `absorb_close_request` call and the `cancel_close_request()` it guards -- run only in the real main loop, which `run_headless_smoke` returns before ever reaching. On an interactive host, dirty a project, click the window's close button, and confirm the `Unsaved Changes` prompt appears and that `Cancel` leaves the window open. Omitting the call breaks the **window close button, Cmd+Q and `SDL_EVENT_QUIT`** and nothing else: `File > Quit` still reaches `begin_session_intent` and still sets `ShellState::should_exit`, so the editor stays closable from the menu. A loud failure rather than a silent data-loss one, but a narrower one than an earlier revision of this line claimed when it said the editor would be *unclosable*.
- MAR-119 E2E editor validation: `./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 5`

## PSD import and reimport

- PSD layer import + re-import smoke test: `./build/marrow_psd_import_smoke assets/fixtures/psd_import_sample.psd assets/fixtures/psd_import_sample_reimport.psd`
- MAR-188's PSD reimport planning, over PSDs SYNTHESISED by the smoke because the
  two checked-in fixtures are four bytes apart and cover one case: the synthesiser
  is gated on reproducing the fixture's layer and bone reports, its extracted
  pixels, and its header -- the header clause caught a three-channel writer whose
  report was already identical -- plus the duplicate-name dedup branch the fixture
  tree cannot reach (Q0, Q0b); then classification is exact-name only, so a rename
  and a group move each produce one Added and one Missing rather than an Updated,
  depth-2 nesting survives element-wise (its first coverage anywhere), escaped
  identities stay distinct where the collision is constructible, duplicate
  candidates and a non-PSD are refused by name, a plan leaves the project's
  serialization, files and whole directory listing byte-identical with every
  staged path under the caller's root and the staged skeleton merged against the
  project's real one, Missing defaults to preservation, two plans agree
  element-wise in ascending identity order, and a project with no provenance plans
  every layer as Added (Q1-Q11):
  `./build/marrow_psd_import_smoke assets/fixtures/psd_import_sample.psd assets/fixtures/psd_import_sample_reimport.psd`
- MAR-189's atomic PSD reimport commit, on bundles built by a real import into a
  DISPOSABLE directory and never against the tracked fixture: a repository-safety
  predicate aborts the process before any writing case, and its three rows prove
  it refuses the tracked fixture bundle and the repo's own build directory (A11);
  staged bundles carry the TARGET's names so the atlas document's `image` member
  survives a byte copy (Q12-Q14); a clean commit walks the whole fifteen-value
  step enum in order and replaces skeleton, atlas, texture and layers with the
  staged bytes; the committed atlas names the texture the PRE-COMMIT atlas named
  and the bundle gains and loses no file; a bundle staged under a different
  texture name is refused by message; an injected failure after EACH of the
  fifteen steps rolls the bundle back byte-for-byte against a recursive listing of
  the project and layer directories and leaves the session's active skeleton
  source and provenance untouched -- except after `CleanJournal`, where the
  completed reimport stands; an unremovable backup is reported as residue rather
  than rolled back; overlays survive element-wise IN MEMORY while provenance is
  rewritten in the plan's order; `preserve=false` drops exactly one identity and
  one slot; a rollback after a successful adoption restores the original skeleton
  to the session; the journal exists in flight and is gone after; and five
  refusals each name their cause (R0-R8, R1b, R1c, R3b). Then the operation: a
  dry run returns the ordered plan with its three counts and leaves both the
  bundle and the staging root empty, an output outside the project bundle and a
  staging root outside the whitelist are each refused BY CODE, approval commits
  and empties the queue, and an unknown id, a whitelist-rejected request and a PSD
  changed since review are each refused without touching a byte (A1-A6):
  `./build/marrow_psd_import_smoke` -- now also `ctest --test-dir build -R marrow.psd_import_smoke`,
  which it was not before this story
- MAR-190's PSD reimport review UI, model and shell. The model layer, UI-free: the
  three review sections partition the plan and preserve its ascending identity
  order, confirmation is refused for a plan carrying a planner error and for one
  with nothing to do, the derived commit plan forgets EXACTLY the ticked
  identities and defaults to none without mutating the review, a PSD that changed
  under an open review or became unreadable is refused as Stale or PlanFailed, a
  confirmed reimport commits the full step ledger and keeps exactly the provenance
  rows that were not forgotten while every other authored field stays
  byte-identical, an injected failure after each of the FIFTEEN commit steps is
  reported as CommitFailed naming that step with the ledger ENDING there (except
  after `CleanJournal`, where the completed reimport stands), and a redo stack the
  user already had survives a failed reimport intact and still applies
  (V1-V9, D1-D2):
  `./build/marrow_psd_import_smoke assets/fixtures/psd_import_sample.psd assets/fixtures/psd_import_sample_reimport.psd`
  -- and the shell, on a fixture built by the REAL importer entirely under the temp
  directory: cancelling a review, closing its modal, a provenance edit that
  outdates it, a vanished PSD and an injected commit failure each leave the
  project, its runtime sources, its bytes, its history and the SELECTION unchanged
  with the staging tree removed (N1-N5); every tracked fixture is byte-identical
  after the run, asserted to EXIST before it is hashed (W1); and a real mouse opens
  the modal from the Project window, finds a row in each section, reaches the
  Forget checkbox inside the modal's reserved control column, ticks it, and
  confirms -- with Escape measured UNABLE to close the modal, which is the property
  the `p_open` design rests on (F1-F2):
  `./build/marrow_editor_shell_smoke --project assets/fixtures/player_idle.marrow --auto-close 5`
- MAR-191's **O1**, the importer's group-record ORDER: the records of the checked-in
  sample and of a synthesised document are read without the importer and must stand in
  Photoshop's order (`lsct` 3 divider first, then the children, then the `lsct` 1
  folder record; [evidence](psd-record-order.md)). That document imports with two
  layers grouped under `torso`, and one whose folder record comes before its children
  is REFUSED by exact message. The same program checks that of two overlapping layers
  the upper one is drawn last, that a hidden group makes no slot and no bone, and that
  an import and a plan accept relative output paths:
  `./build/marrow_psd_import_smoke assets/fixtures/psd_import_sample.psd assets/fixtures/psd_import_sample_reimport.psd`
- The masks of PSD layers and groups ([what files hold and how to check against real
  ones](psd-layer-masks.md)): user and vector masks, both together, densities, fill layers
  with and without their shape in the pixels and nested group masks, each against the exact
  image of the layer; every refusal by its whole message; damaged sizes, which must reserve
  nothing (the run stays below 10 MB); and two reimport plans with a changed mask:
  `./build/marrow_psd_import_smoke assets/fixtures/psd_import_sample.psd assets/fixtures/psd_import_sample_reimport.psd`

## Agent and MCP

- `marrow` command, including drawing without a window and the read, edit, save and compare sequence: `python3 tools/tests/test_marrow_cli.py build/marrow` (standard library only); also registered as CTest `marrow.cli`. Where the process gets no GPU it prints `SKIP render: …` and still checks the rest. Usage: `docs/root1/cli.md`.
- `marrow mcp`, the command as an MCP server, in hand-written JSON-RPC lines: `python3 tools/tests/test_marrow_mcp.py build/marrow` (standard library only); also registered as CTest `marrow.mcp`. Its `ProcessTests`, about calls that wait, fail or are given up, are skipped on Windows.
- `marrow mcp` through the client of the official MCP SDK, by hand and in a virtual environment outside of the repository: `<venv>/bin/python tools/mcp/check_with_sdk.py build/marrow`, once with `pip install mcp` and once with `pip install 'mcp<2'`, whose client speaks only the older revisions of the protocol. When the specification has a new revision, a failure with the newest SDK is the sign that `src/cli/mcp.cpp` has to learn it.
- `marrow` and the editor on one project at the same time, without a window, a GPU or a network. The two Python files skip their tests on Windows:
  - The locks and the folder the two talk through: `./build/marrow_project_live_tests`; also registered as CTest `marrow.project_live`.
  - Reads, edits, saves and `undo` of the command in an open editor, and what the person sees of them: `python3 tools/tests/test_marrow_live.py build/marrow build/marrow_live_host`; also registered as CTest `marrow.live`. `marrow_live_host` is the editor without its window and is built with the tests. One class or test runs when its name follows, such as `LiveCommandTests`.
  - What the editor does when git or another program changes the project file: `python3 tools/tests/test_editor_disk_changes.py build/marrow build/marrow_live_host`; also registered as CTest `marrow.editor_disk_changes`. Its test with `git checkout` needs `git`.
  - Agents, other programs and the agent socket while the person uses a field, a button or a drop-down of the editor, whose panels ImGui draws here without a window: `python3 tools/tests/test_editor_text_fields.py build/marrow build/marrow_live_host`; also registered as CTest `marrow.editor_text_fields`.
- AI Agent Control (MCP) launch:
  1. Start Maroow with agent port: `./build/marrow_editor_shell --agent-port 9876`
  2. Start MCP server: `source tools/mcp/venv/bin/activate && python3 tools/mcp/server.py`
  3. Test end-to-end: `source tools/mcp/venv/bin/activate && python3 tools/mcp/test_client.py`
- MCP schema syntax validation: `tools/mcp/venv/bin/python -m py_compile tools/mcp/server.py tools/mcp/test_client.py tools/mcp/tools/editing.py tools/mcp/tools/inspection.py`
- Agent registry validation (69 operations, including parameter, animation-duration, timeline-interpolation, timeline-curve-mode, timeline-loop-boundary, timeline key-time scaling, mesh weight rebind, deterministic automatic weight generation, and constraint rename/delete authoring): `./build/marrow_agent_dispatch_smoke`
- Parameter Agent/MCP E2E: start `./build/marrow_editor_shell --project assets/fixtures/parameter_face_basic.marrow --agent-port 9876`, then run `tools/mcp/venv/bin/python tools/mcp/test_client.py --parameter-only`
- MCP transport safety: `python3 -W error::ResourceWarning tools/mcp/test_transport.py -v` (Python 3.9+, standard library only); also registered as CTest `marrow.mcp_transport`.
- MCP stdio integration: `tools/mcp/venv/bin/python -W error::ResourceWarning tools/mcp/test_stdio.py -v`. Transport/timeout contracts are in `tools/mcp/README.md`; Phase 1 execution evidence is in `docs/superpowers/plans/2026-09-12-mcp-transport-safety.md`.

## Runtime, binary format and C API

- Bootstrap smoke test: `./build/marrow_bootstrap`
- Runtime fixture smoke test: `./build/marrow_fixture_smoke`
- Runtime inspection CLI: `./build/marrow_inspect assets/fixtures/player_idle.mskl`
- Runtime binary inspection CLI: `./build/marrow_inspect assets/fixtures/player_idle.mbin`
- C API smoke test: `./build/marrow_c_smoke`
- Binary fixture regeneration: `./build/marrow_inspect --export-binary assets/fixtures/player_idle.mbin assets/fixtures/player_idle.mskl`
- JSON vs quantized binary runtime comparison with error and size stats: `./build/marrow_inspect --compare assets/fixtures/player_idle.mbin assets/fixtures/player_idle.mskl`
- AnimationState, skin, inherit timeline, non-uniform inherit modes, skin-scoped constraint, linked-mesh, weighted-mesh, FFD deform, IK, path/transform, and physics runtime validation: `./build/marrow_fixture_smoke assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl`
- Quantized binary runtime smoke validation: `./build/marrow_fixture_smoke assets/fixtures/player_idle.mbin assets/fixtures/player_idle.matl`
- MAR-119 E2E export round-trip: `./build/marrow_project_smoke assets/fixtures/player_idle.marrow --export-runtime /tmp/marrow_e2e_export.mskl --export-binary /tmp/marrow_e2e_export.mbin`
- MAR-119 E2E exported runtime smoke: `./build/marrow_fixture_smoke /tmp/marrow_e2e_export.mskl /tmp/player_idle.matl`
- MAR-119 E2E exported file inspection: `./build/marrow_inspect /tmp/marrow_e2e_export.mskl`
- MAR-119 E2E JSON vs binary comparison: `./build/marrow_inspect --compare /tmp/marrow_e2e_export.mbin /tmp/marrow_e2e_export.mskl`

## Renderer

- Rendering validation target: `./build/marrow_renderer_sample`
- Interactive sokol_gfx region-attachment validation: `./build/marrow_renderer_sample assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl`
- Headless renderer smoke validation: `./build/marrow_renderer_sample --auto-close 2 assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl`
- Renderer HUD/report validation without window startup: `./build/marrow_renderer_sample --hud --skip-render assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl`
- Headless renderer HUD validation on Metal-capable hosts: `./build/marrow_renderer_sample --hud --auto-close 2 assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl`
- Atlas texture decode, UV sampling, white-fallback validation, streaming VBO batch merging, and draw-call logging without window startup: `./build/marrow_renderer_sample --skip-render assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl`
- Setup-pose, clipping-mask, sequence-attachment, animated slot-timeline, GPU-skinned weighted-mesh, and FFD deform validation: `./build/marrow_renderer_sample assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl`
- Slot blend-mode, straight-alpha/PMA two-color tint, and framebuffer blend smoke validation: `./build/marrow_renderer_sample assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl`
- Sokol shader regeneration on supported host platforms: `cmake --build build --target marrow_renderer_shaders`
- Parameter face renderer preparation: `./build/marrow_renderer_sample --skip-render assets/fixtures/parameter_face_basic.mskl assets/fixtures/parameter_face_basic.matl`
- Parameter deformer renderer preparation: `./build/marrow_renderer_sample --skip-render assets/fixtures/parameter_deformer_grid.mskl assets/fixtures/parameter_face_basic.matl`
- Atlas-free ArtPath renderer preparation: `./build/marrow_renderer_sample --no-atlas --skip-render assets/fixtures/art_path_stroke.mskl`
- Use `./build/marrow_renderer_sample` to verify atlas-backed setup-pose region draw preparation, clipping-mask propagation, sequence frame selection, GPU-skinned weighted-mesh draw preparation, animated slot presentation, slot blend modes, straight-alpha/PMA two-color tint propagation, and the single-color shader fast path from the checked-in fixtures

## Spine import and validator

- Imported Spine runtime inspection CLI: `./build/marrow_inspect assets/fixtures/spine_import_sample.mskl`
- Spine JSON import CLI: `./build/spine_to_marrow assets/fixtures/spine_import_sample.json /tmp/spine_import_sample.mskl`
- Spine JSON import report CLI: `./build/spine_to_marrow --report /tmp/spine_import_report.json assets/fixtures/spine_import_sample.json /tmp/spine_import_sample.mskl && python3 -m json.tool /tmp/spine_import_report.json > /dev/null`
- Spine atlas import CLI: `./build/spine_to_marrow assets/fixtures/spine_import_sample.atlas /tmp/spine_import_sample.matl`
- Skeleton validator CI report: `./build/marrow_validator --skip-render --report /tmp/player_idle_validator.json assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl && python3 -m json.tool /tmp/player_idle_validator.json > /dev/null`
- Skeleton validator selected animation/skin sample: `./build/marrow_validator --skip-render --animation idle --skin default --time 0.2 --report /tmp/player_idle_idle_validator.json assets/fixtures/player_idle.mskl assets/fixtures/player_idle.matl && python3 -m json.tool /tmp/player_idle_idle_validator.json > /dev/null`
- Spine import-report validator integration: `./build/spine_to_marrow --report /tmp/spine_import_report.json assets/fixtures/spine_import_sample.json /tmp/spine_import_sample.mskl && ./build/spine_to_marrow assets/fixtures/spine_import_sample.atlas /tmp/spine_import_sample.matl && ./build/marrow_validator --skip-render --import-report /tmp/spine_import_report.json --report /tmp/spine_import_validator.json /tmp/spine_import_sample.mskl /tmp/spine_import_sample_hero_page.matl && python3 -m json.tool /tmp/spine_import_validator.json > /dev/null`
- Spine JSON + atlas importer smoke test (includes curve, weighted-mesh pruning, owl zero-weight weighted-mesh, and tank weighted-clipping regressions, and the poses of the five examples against Spine's rules): `./build/marrow_spine_import_smoke assets/fixtures/spine_import_sample.json assets/fixtures/spine_import_sample.atlas`; also registered as CTest `marrow.spine_import`.
- Official Spine 4.2 example JSON import batch (owl, goblins, spineboy, tank, raptor): `mkdir -p /tmp/marrow-mar113-batch && for asset in owl goblins spineboy tank raptor; do ./build/spine_to_marrow assets/spine-examples/$asset/$asset-pro.json /tmp/marrow-mar113-batch/$asset.mskl || exit 1; done`
- Official Spine 4.2 example atlas import batch: `for asset in owl goblins spineboy tank raptor; do ./build/spine_to_marrow assets/spine-examples/$asset/$asset.atlas /tmp/marrow-mar113-batch/$asset.matl || exit 1; done`
- Official Spine 4.2 example metadata inspection batch: `for asset in owl goblins spineboy tank raptor; do echo "== $asset =="; ./build/marrow_inspect /tmp/marrow-mar113-batch/$asset.mskl | sed -n '1,3p' || exit 1; done`
- Validated Spine 4.2 example counts on this host: `owl bones=20 slots=27 skins=1 animations=6; goblins bones=21 slots=23 skins=3 animations=1; spineboy bones=67 slots=52 skins=1 animations=11; tank bones=115 slots=200 skins=1 animations=2; raptor bones=76 slots=36 skins=1 animations=5`
- Official Spine 4.2 example runtime smoke batch: `for asset in owl goblins spineboy tank raptor; do ./build/marrow_fixture_smoke /tmp/marrow-mar113-batch/$asset.mskl /tmp/marrow-mar113-batch/$asset.matl || exit 1; done`
- Official Spine 4.2 example setup-pose renderer prep batch: `for asset in owl goblins spineboy tank raptor; do ./build/marrow_renderer_sample --skip-render /tmp/marrow-mar113-batch/$asset.mskl /tmp/marrow-mar113-batch/$asset.matl || exit 1; done`
- Imported Spine 4.2 example headless renderer note: `./build/marrow_renderer_sample --auto-close 2 /tmp/marrow-mar113-batch/owl.mskl /tmp/marrow-mar113-batch/owl.matl` reaches setup-pose preparation, then fails in this sandbox with `Failed to create a Metal device for the headless renderer`; use a Metal-capable interactive host to visually confirm rendered setup poses.

## Threading

- Concurrent shared-SkeletonData runtime stress test: `./build/marrow_thread_stress assets/fixtures/player_idle.mskl`
- ThreadSanitizer configure for the concurrent runtime stress target: `cmake -S . -B build-tsan -DMARROW_ENABLE_THREAD_SANITIZER=ON`
- ThreadSanitizer build for the concurrent runtime stress target: `cmake --build build-tsan --target marrow_thread_stress`
- ThreadSanitizer concurrent runtime stress validation: `./build-tsan/marrow_thread_stress assets/fixtures/player_idle.mskl`

## Benchmarks

- Release benchmark configure: `cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release`
- Release benchmark build: `cmake --build build-bench --target marrow_benchmark`
- Parameter/deformer benchmark: `./build-bench/marrow_benchmark --parameter-deformers --skeletons 200 --frames 240`
- Stress harness benchmark (100 synthetic medium skeletons by default): `./build-bench/marrow_benchmark`
- Constraint performance acceptance benchmark: `./build-bench/marrow_benchmark --frames 240 --samples 5`
- Current validated default stress metrics on this host: `frame_ms=1.94`, `score=100`, `animation_us=1.53`, `transform_us=0.00`, `skinning_us=0.04`, `constraint_us=13.81`, `render_us=0.00`, `max_skeletons_60fps=858.35`
- Default stress before/after comparison (original profiling baseline from the runtime performance brief vs the current validated MAR-104 acceptance run on this host):

| Metric | Original profiling | Current validated | Target | Status |
| --- | ---: | ---: | ---: | --- |
| Animation us/skeleton | 81.00 | 1.53 | <30.00 | PASS |
| Skinning us/skeleton | 79.00 | 0.04 | <5.00 | PASS |
| Constraint us/skeleton | 56.00 | 13.81 | <25.00 | PASS |
| Render us/skeleton | 12.00 | 0.00 | <12.00 | PASS |
| Transform us/skeleton | 4.00 | 0.00 | <4.00 | PASS |
| Total us/skeleton | ~232.00 | ~15.38 | <76.00 | PASS |
- MAR-104 brief reference: the story estimated `59us * 0.55 ~= 32us`; the validated acceptance run now measures `constraint_us=13.81`.
- Spine motion, 2026-12-26, medians of 7 runs of the acceptance benchmark in turn with the commit before (`b129301`: `frame_ms=1.41`, `constraint_us=9.83`, `checksum=59403.79`): constraint keys and exact angles `frame_ms=1.42`, `constraint_us=9.87`, `checksum=59422.32`. The checksum changes because exact angles move the poses of IK by fractions of a unit. They move existing rigs a little as well: in `assets/fixtures` the bones of IK by at most 0.54 units, and the tip of the ribbon in `physics_constraints.mskl`, while its physics runs, by 3.5 units in one run and 6.2 in another. The world-space transform constraint and `order` after that change nothing in the benchmark, which uses neither: `frame_ms=1.42` against 1.44, the same checksum. Nor do the dark color track and the import of color and deform keys: `frame_ms=1.41` against 1.40 before them and 1.43 for `b129301`, the same checksum. On real rigs, `Skeleton::apply_animation` and `update_world_transforms` of the imported spineboy and raptor, every animation at 60 frames a second: 7.94 and 7.07 us a frame against 8.83 and 8.50 for `b129301`, because the key cursors are now prepared only for bones that have a track. A curve for y, and curves that are followed between two entries of their table, change that by a few percent: 8.13 and 7.36 us against 8.23 and 7.09 before them and 9.42 and 8.59 for `b129301`, medians of 11 runs with the same files on a busier machine. The benchmark has `frame_ms=1.46` against 1.52 for `b129301`, and `checksum=59422.32` as before them. Loading spineboy takes 10.4 ms against 9.0 for `b129301`.
- Stress harness benchmark with custom skeleton count and bone complexity: `./build-bench/marrow_benchmark --skeletons 150 --bones 96`
- Stress harness benchmark with an active synthetic clip stack: `./build-bench/marrow_benchmark --skeletons 150 --bones 96 --clips`
- Idle constraint dirty-skip benchmark: `./build-bench/marrow_benchmark --skeletons 200 --constraint-drive idle`
- Partial constraint dirty-skip benchmark: `./build-bench/marrow_benchmark --skeletons 200 --constraint-drive partial`
- Release 60fps target validation for 200 medium skeletons: `./build-bench/marrow_benchmark --skeletons 200`
- Benchmark timing note: run `marrow_benchmark` commands without concurrent build/test workloads; parallel renderer/test activity can perturb the profiler-overhead guard.
- Current validated 200-skeleton release metrics on this host: `frame_ms=4.45`, `score=100`, `animation_us=1.98`, `transform_us=0.07`, `skinning_us=1.17`, `constraint_us=15.12`, `render_us=0.00`, `max_skeletons_60fps=749.03`
- 200-skeleton before/after comparison (original profiling baseline from the MAR-099 story brief vs the current validated release run on this host):

| Metric | Original profiling | Current validated | Target | Status |
| --- | ---: | ---: | ---: | --- |
| Animation us/skeleton | 81.00 | 1.98 | <30.00 | PASS |
| Skinning us/skeleton | 79.00 | 1.17 | <5.00 | PASS |
| Constraint us/skeleton | 56.00 | 15.12 | <25.00 | PASS |
| Render us/skeleton | 12.00 | 0.00 | <12.00 | PASS |
| Transform us/skeleton | 4.00 | 0.07 | <4.00 | PASS |
| Total us/skeleton | ~232.00 | ~18.34 | <76.00 | PASS |
- Current validated clip-stack stress metrics on this host: `clips=1`, `break_clip=150.00`, `skinning_us=1.10`, `frame_ms=5.65`, `score=100`
- SoA/SIMD bone propagation benchmark: `./build-bench/marrow_benchmark --simd-propagation --bones 1024`
- Current validated SIMD propagation metrics on this host: `path=neon`, `world_bytes_per_bone=24`, `speedup=1.93x`
- Animation-layer overhead benchmark (walk + breathing additive + aim override): `./build-bench/marrow_benchmark --animation-layers --skeletons 400 --bones 128 --frames 360`
- Runtime visibility culling + update-throttling stress benchmark: `./build-bench/marrow_benchmark --runtime-stress assets/fixtures/player_idle.mskl`

## Display and platform qualification

- Debug display qualification configure: `cmake -S . -B build-display -DCMAKE_BUILD_TYPE=Debug -DMARROW_ENABLE_DISPLAY_TESTS=ON`
- Display qualification build: `cmake --build build-display`
- Windowing display tests: `ctest --test-dir build-display --output-on-failure -L windowing`
- Renderer/display tests: `ctest --test-dir build-display --output-on-failure -L display`
- Release platform qualification configure: `cmake -S . -B build-platform-release -DCMAKE_BUILD_TYPE=Release -DMARROW_ENABLE_DISPLAY_TESTS=ON`
- Release platform qualification build: `cmake --build build-platform-release`
- Release platform qualification suite: `ctest --test-dir build-platform-release --output-on-failure`
- Windows VS2022 x64 configure: `cmake -S . -B build-msvc -G "Visual Studio 17 2022" -A x64 -DMARROW_ENABLE_DISPLAY_TESTS=ON`
- Windows Debug build/test: `cmake --build build-msvc --config Debug` then `ctest --test-dir build-msvc -C Debug --output-on-failure`
- Windows Release build/test: `cmake --build build-msvc --config Release` then `ctest --test-dir build-msvc -C Release --output-on-failure`
- Windows portable folder/ZIP staging: `cmake --build build-msvc --config Release --target marrow_portable_stage`

## Fixture JSON inspection

- Fixture skeleton inspection: `python3 -m json.tool assets/fixtures/player_idle.mskl > /dev/null`
- Linked-mesh deform inheritance fixture inspection: `python3 -m json.tool assets/fixtures/linked_mesh_deform_inheritance.mskl > /dev/null`
- IK fixture inspection: `python3 -m json.tool assets/fixtures/ik_constraints.mskl > /dev/null`
- Inherit timeline + skin-scoped constraint fixture inspection: `python3 -m json.tool assets/fixtures/skin_inherit_constraints.mskl > /dev/null`
- Non-uniform inherit-mode fixture inspection: `python3 -m json.tool assets/fixtures/inherit_modes_nonuniform_scale.mskl > /dev/null`
- Path/transform fixture inspection: `python3 -m json.tool assets/fixtures/path_transform_constraints.mskl > /dev/null`
- Physics fixture inspection: `python3 -m json.tool assets/fixtures/physics_constraints.mskl > /dev/null`
- Spine importer fixture inspection: `python3 -m json.tool assets/fixtures/spine_import_sample.json > /dev/null`
- Imported Spine runtime fixture inspection: `python3 -m json.tool assets/fixtures/spine_import_sample.mskl > /dev/null`
- Imported Spine atlas page fixture inspection: `python3 -m json.tool assets/fixtures/spine_import_sample_hero_page.matl > /dev/null`
- Imported Spine atlas second-page fixture inspection: `python3 -m json.tool assets/fixtures/spine_import_sample_fx_page.matl > /dev/null`
- Fixture atlas inspection: `python3 -m json.tool assets/fixtures/player_idle.matl > /dev/null`
- Fixture editor project inspection: `python3 -m json.tool assets/fixtures/player_idle.marrow > /dev/null`
- Parameter face fixture inspection: `python3 -m json.tool assets/fixtures/parameter_face_basic.mskl > /dev/null`
- Parameter project fixture inspection: `python3 -m json.tool assets/fixtures/parameter_face_basic.marrow > /dev/null`
- Parameter deformer fixture inspection: `python3 -m json.tool assets/fixtures/parameter_deformer_grid.mskl > /dev/null`
- Parameter expression/lip-sync fixture inspection: `python3 -m json.tool assets/fixtures/parameter_expression_lipsync.mskl > /dev/null`
- ArtPath fixture inspection: `python3 -m json.tool assets/fixtures/art_path_stroke.mskl > /dev/null`

## Runtime and Renderer Unit Cases

`./build/marrow_unit_tests` currently reports these 31 named cases (validated 2026-07-21):

- `Interpolation Edge Cases`
- `Constraint Fast Math Approximations`
- `Animation Float Storage And Constant Pruning`
- `Animation Timeline Index And Sampling Cursor`
- `Animation Explicit Duration`
- `Matrix Composition`
- `Topological Bone Reorder`
- `SkeletonData Children Map And Tip Cache`
- `SIMD World Transform Propagation`
- `Constraint Hot Path Allocations`
- `Constraint Dirty Skip Preserves Output`
- `Constraint Dirty Skip Re-evaluates Only Affected Constraints`
- `IK Solving`
- `Physics Stepping`
- `SkeletonBounds Queries`
- `Custom Allocator Lifecycle`
- `AnimationState Snapshot Restore`
- `Animation Layers`
- `Concave Stencil Clipping`
- `Nested Stencil Restoration`
- `Dynamic Mesh Cache Static Payload And Deform Updates`
- `Dynamic Mesh Clipping Uses Stencil Only`
- `PreparedScene Cache Dirty Updates`
- `Parameter Definitions And Composition`
- `Parameter State Transition Semantics`
- `Parameter Shape Final Offsets`
- `Parameter Deformer And ArtPath Evaluation`
- `Parameter Loader Validation`
- `Binary Key Quantization And Reduction`
- `Binary Multi-Turn Rotate Fallback`
- `Runtime Profiler Frame`
