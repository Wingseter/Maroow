# Editing P1 Limitation Inventory

> Measured at MAR-191. The September refactoring then gave the app and the smoke
> one shared `draw_shell_frame`, so **L-A1** and **L-D5**, which are about two
> hand-duplicated frame bodies, describe code that no longer exists.

**What this is, and why it exists.** Editing P1 (MAR-154–191) recorded its
limitations story by story, in nine `### Not independently covered` sections and
in prose scattered across `## Repo facts that outlive their story`, MAR-180's
fsync paragraphs, MAR-181's `### Two gaps recorded rather than half-closed`, and
MAR-190's design. `shell_main.cpp`'s frame body had to be written **seven times**
and `commit_path_choice` **five** before anyone could see they were one entry
each. This table is the maintainable copy.

**The rule that keeps it maintainable.** The `history/` files stay
**untouched** — a story file is the record of what that story saw, and it is a
historical measurement. When a later story closes an entry it edits **this row**,
adding "closed by MAR-NNN", and adds nothing to and removes nothing from any
story file. Reference a row by its `L#` rather than restating it.

**How it was derived, and how to falsify it.** From **84 bullets across 9
sections** measured at `435250e` **before this table existed**, plus the
non-section sources named above. Re-running that census today reports **96 across
11**: MAR-190 landed at `947191b` with six of its own, and MAR-191's validation
section adds six more. That is the census moving, not the derivation being wrong;
the basis is anchored to the SHA above. **Do not re-derive the row count by subtracting collapses
from 84**: bullets 27, 41, 57 and 66 are *compound* "carried forward" entries
naming five or six limitations each, so the bullet count and the row count are
not related by arithmetic. Count rows directly.

| Class | Meaning | Who can close it |
|---|---|---|
| **A** | Coverage gap — a surface exists and no test reaches it | A story with a test budget |
| **B** | Evidence gap — covered in form; no mutation proves the cover bites | An inversion; cheap |
| **C** | Unreachable — written, correct by inspection, no input reaches it | Nobody — record, do not "fix" |
| **D** | Compiler blindness — a list or chain the compiler cannot police | A consumer-side test, or `-Werror=switch` |
| **E** | Known product defect — wrong or surprising behaviour, unfixed | A product story |
| **F** | Permanently open — quantified over a set the program cannot enumerate | A decision nobody has taken |
| **G** | Human/hardware required — an interactive host, a GPU, a second volume | Not an agent |
| **I** | Deliberate decision — intended behaviour, recorded so it is not re-litigated | Nobody, unless the decision changes |

**Class I is a MAR-191 split, and it is the most useful thing in this table.**
The eight classes this story inherited put "a PSD reimport erases every skin"
and "`--auto-close` bypasses the prompt by design" in the same bucket. Twenty
rows below are a recorded decision rather than a defect. A reader scanning for
work to do should read **E**, not **E ∪ I**.

## A — coverage gap

| L# | Limitation | Recorded by |
|---|---|---|
| L-A1 | `shell_main.cpp`'s **interactive** frame body is reachable from no test; C11 pins only the smoke's copy, so deleting the interactive `apply_pending_file_action` call is invisible | 181, 182, 183, 184, 185, 186, 187 |
| L-A2 | `commit_path_choice` (`shell_file_paths.cpp`, one call site inside the chooser modal) has zero end-to-end coverage — no smoke in `src/editor/` clicks `"Choose"` | 181, 183, 184, 185, 186, 187 |
| L-A3 | MAR-189's `Approve` button is not proven to call `apply_agent_review`; `CheckFrameBodies.cmake` lists `draw_agent_window` as app-only | 189 |
| L-A4 | MAR-189's rollback seam cannot fail the **session call** inside a rollback step | 189 |
| L-A5 | `make_psd_provenance` has no production caller outside `psd_import_smoke.cpp`. (`plan_psd_reimport` gained one at `agent_handlers_management.cpp:99`; that half is **closed by MAR-189**) | 188 |
| L-A6 | MAR-188's `preserve` is exposed and nothing consumes it | 188 |
| L-A7 | MAR-187's F1 proves the severity filter and one Fix button on screen; the group headers, the row Selectables' text and the counts line are covered UI-free only | 187 |
| L-A8 | MAR-185's **scale** materialize arm (`agent_handlers_editing.cpp:2064`) has no case; the byte-identical retime arm at `:997` does | 185 |
| L-A9 | MCP coverage for MAR-185's two tools was count-only: the test client of the Python server asserted set equality and nothing about either schema or `required` set. **Closed by `marrow mcp`**: that server is gone, and `marrow` checks every argument against the one schema table that `marrow help` prints (`agent_operation_schemas.cpp`); `marrow.agent_dispatch_smoke` checks the table | 185, closed 2026-12-26 |
| L-A10 | Only the `Mode` combo is proved on screen; the lane's diamonds, the toolbar buttons and the dopesheet row are covered UI-free only | 185 |
| L-A11 | `merge_inherit_timeline`'s `replace_existing_times = false` arm has no product caller | 184, 185 |
| L-A12 | No pixel is asserted for the Inherit dopesheet row; `build_tracks` producing it is not the dopesheet drawing it | 184 |
| L-A13 | MAR-182's `absorb_close_request` / `cancel_close_request()` call site lives in the real main loop and is covered only by a manual check | 182 |
| L-A14 | MAR-189's A5/A6 do not go through the C ABI — `MarrowProject` is opaque outside `marrow_c.cpp` | 189 |
| L-A15 | MAR-190's scrolling path is never exercised by a mouse — F1/F2 use a plan that fits the modal | 190 |
| L-A16 | No PSD written by Photoshop is checked in. The record order rests on O1's byte check of the fixture and the synthesiser and on [the evidence note](psd-record-order.md) | drawing fixes, 2026-12-25 |

## B — evidence gap

| L# | Limitation | Recorded by |
|---|---|---|
| L-B1 | MAR-186's seven severity **assignments** had no inversion; `check_invariants` recomputes its tallies from the same `issue.severity` it compares against, so a misassignment moves both sides together. **Closed by MAR-191** (V1–V7, `diagnostics.cpp:203, 456, 504, 544, 596, 629, 764`) | 186, 187, closed by 191 |
| L-B2 | `PreviewStaleSkin` (`diagnostics.cpp:629`) has **no per-issue severity detector**; it reddens only through G10's aggregate counts, which the fixture makes asymmetric on purpose. Covered, but one fixture edit from ceasing to be, and nothing would announce that | 191 (measured) |
| L-B3 | MAR-186's V2/V5 failure messages state the expectation and never print the actual severity (`expected a … Warning …; got code '…' fix '…'`), so a reader must re-run to learn what the harness already knew. G7's message does print it | 191 (measured) |
| L-B4 | The severity register measures the **first** detector by run order and cannot enumerate over-determination, because `marrow_project_smoke` aborts at its first failure | 191 (measured) |
| L-B5 | MAR-186's G4/G5 are witnesses with no story-owned inversion, and G0's byte-identity half is a non-effect assertion | 186 |
| L-B6 | MAR-186's AC5 selection half is proved structurally (the collector takes no `SelectionSet`), not by assertion | 186 |
| L-B7 | MAR-187's V0 zero-mutation half is structural, not measured | 187 |
| L-B8 | Which of the eight erase arms a wrong-**record** mutation is caught in is a per-arm claim; the first X1 covered three arms while the prose implied all eight | 187 |
| L-B9 | Fourteen `TimelineKeyKind` switch arms are deliberately uninverted — eleven fall through to the correct answer, three are unreachable | 185 |
| L-B10 | `export.preview` carries no inherit data; A6's assertion is a non-effect witness with no story-owned inversion | 185 |
| L-B11 | MAR-185's A4 "the key still exists" half is not falsifiable, and its error code is over-determined by a pre-existing registry-metadata guard | 185 |
| L-B12 | Inherit undo/redo has no failing detector MAR-185 owns | 185 |
| L-B13 | MAR-184's P4 and the equivalence half of P12 have no story-owned inversion | 184, 185 |
| L-B14 | MAR-184's P10a/P10b have no clean inversion — dropping the bone check fails P10b with the same message by a different route | 184 |
| L-B15 | `marrow_inspect --compare` is a regression witness only for MAR-184: it runs over `player_idle`, which carries no inherit data | 184 |
| L-B16 | MAR-181's load-bearing C11 assertion is `pending_file_application.has_value()`; the `project_path.filename()` check beside it is near-tautological | 181 |
| L-B17 | MAR-189's R1b `image` clause is a witness for a structural reason — its remaining degree of freedom is supplied by the test | 189 |
| L-B18 | MAR-190's P1 is a compatibility **witness**: a provenance-free project draws no `Reimport PSD...` button, green on the pristine tree, and **the negative direction — that the button is correctly hidden — has no gate** | 190 |
| L-B19 | Three readings of the [mask flags of a PSD](psd-layer-masks.md) rest on no file that could refute them: that an unlinked mask stays where it is (seen only on two groups at 0, 0), that an inverted one has to be refused (never seen), and that "switched off" beside "from other data" is about channel -2 (never seen) | PSD masks, 2026-12-26 |

## C — unreachable

| L# | Limitation | Recorded by |
|---|---|---|
| L-C1 | MAR-187's `nothing changed → cancel()` branch — the freshness preflight guarantees a live issue always has something to repair | 187 |
| L-C2 | `describe_missing_target`'s `PreviewStaleAnimation`, `PreviewStaleSkin` and `ProjectUnsavedChanges` arms — they carry no selection, so the guard above the switch returns first | 187 |
| L-C3 | `reset_preview_reference`'s five non-preview arms — MAR-186 attaches that fix id to exactly two codes | 187 |
| L-C4 | `collect_session_diagnostics`' `nullopt` branch is unreachable through the agent (`agent_dispatch.cpp:542` rejects first); its `base_skeleton_document() == nullptr` sub-condition is not separately reachable at all | 186 |
| L-C5 | No save-time validation of `image_file`: every write path constructs it from `filename()` and structurally cannot produce a separator | 188 |
| L-C6 | `sort_retimed_timelines`' seventh call is provably a no-op — a retime applies one shared clamped delta, which preserves index order | 185 |
| L-C7 | `set_animation_duration`'s seventh fold is correct by inspection and unreachable by test (four production call sites, not two) | 185 |
| L-C8 | AC1's "finite" half is only partially reachable from a file — JSON has no NaN literal and the tokenizer refuses an out-of-range exponent, so from a `.marrow` the rule bites only on a finite magnitude over float32 max | 184 |
| L-C9 | `EXDEV` is **structurally** unreachable on the placement path, not merely unobserved: `write_file_atomically` places its temporary in the destination's own directory (`atomic_file_write.cpp:61-78`) | 189 |
| L-C10 | `DiagnosticPanel::Hierarchy` and `::Inspector` do not exist; three panels serve four of AC2's five destinations, and no MAR-186 code is a hierarchy-scoped problem | 187 |

## D — compiler blindness

| L# | Limitation | Recorded by |
|---|---|---|
| L-D1 | Populating `OverlayRecordKey` is not compiler-checked, and the `static_assert` beside `collect_orphan_animation_overlays`' seven family calls is a **tautology** — `kSweptOverlayFamilyCount` is initialised from the same literal it is compared against | 186, 187 |
| L-D2 | `-Wswitch` warns but does not stop the build, GCC needs `-Wall` for the same diagnostic, and the build still has no `-Wall`/`-Wextra` | 185, 186 |
| L-D3 | `ProblemsSeverityFilter::` and `DiagnosticPanel::` appear outside their switch files as member defaults and test expectations | 187 |
| L-D4 | MAR-189's staged-atlas naming rule has **two** implementations kept in sync by hand — `plan_scenario` re-derives it instead of calling `plan_project_reimport`. The cost is locality, not coverage: MAR-189's case A5 guards it in both directions, but a break surfaces in an agent-approval case rather than beside the rule | 189 |
| L-D5 | The two hand-maintained frame bodies are policed only by `cmake/CheckFrameBodies.cmake`, whose regex `draw_[a-z_]+windows?\(` **does not match modals** | 182, 187, 191 |

## E — known product defect

| L# | Limitation | Recorded by |
|---|---|---|
| L-E1 | **A PSD reimport erases every skin.** `psd_import.cpp:1041` is `root->erase("skins")`, with `bones` and `slots` replaced wholesale above it. MAR-189 refuses to build on it rather than papering over it; the importer is unfixed | 188, 189 |
| L-E2 | Slot names are unstable across imports — adding a layer can rename an untouched slot, because the dedup uses a document-global census (`psd_import.cpp:814-826`), surfaced as `proposed_slot_name` differing from `current_slot_name` on an `Updated` row | 188, 189, 190 |
| L-E3 | `normalize_mesh_weights` **creates** its target instead of validating it, and `AttachmentSelection` and `MeshWeightTarget` are transposed | 187 |
| L-E4 | `serialize_project` is not bit-exact for doubles needing 17 significant digits | 186 |
| L-E5 | The runtime accepts a negative first inherit key time, and a `.mskl` may carry inert `curve` data on an inherit key. Only the project layer refuses either | 184, 186, 187 |
| L-E6 | The empty-edit hazard is fixed only for the inherit family; siblings still emit `"attachment": []` and produce an unloadable `.mskl` | 184, 186, 187 |
| L-E7 | An inherit lane can be pruned out of existence and cannot be re-created from the dopesheet, because a row exists only for a materialized timeline | 185 |
| L-E8 | An agent-driven `animation.rename` leaves the GUI clipboard stale; `sync_shell_from_editor_session_if_revised` cannot tell a rename from a selection change | 185 |
| L-E9 | macOS case duplicates of a **missing** file remain two recent-project entries — `weakly_canonical` converges only for files that exist | 183, 186, 187 |
| L-E10 | A settings write failure is reported once and then forgotten; the in-memory list keeps the change, so the session behaves as if it persisted and the next launch disagrees | 183 |
| L-E11 | Up to `kRecentProjectLimit` `stat` calls per frame while the submenu is open, and a `stat` on a dead network mount can block one | 183 |
| L-E12 | **The largest orphan class is unreachable.** An overlay naming a missing bone or slot makes the project **unopenable**, and it is reported by nobody — the user sees only the runtime's load error | 186 |
| L-E13 | The New form keeps the stale-`opened` hole the chooser lost; it self-heals on the next `begin_file_action(New)` and nothing in the machine reads it | 182 |
| L-E14 | New writes `active_animation: "idle"` for a rig that may have no `idle` clip | 181 |
| L-E15 | MAR-187's Fix button was **off-window** until F1 found it — a default `Selectable` spans the content region, so the `SameLine()` button landed past the right edge, unreachable by mouse. Fixed; recorded because every UI-free case passed the whole time | 187 |
| L-E16 | **A pixel-only PSD edit is not stale.** Same layers, same classification, same digest; the reimport proceeds and the new pixels ship. A changed mask is such an edit | 190 |
| L-E20 | Spine import: keys of path and physics constraints are dropped with only a diagnostic (`constraint_timelines_skipped`), and so are all physics constraints and the path constraint of the tank example, whose 36 tread bones therefore do not move | drawing fixes, 2026-12-25 |
| L-E21 | Spine import: some tracks are dropped with only a diagnostic that counts them (`report_skipped_timelines`): tracks of one axis such as `translatex` or `scaley`, bone `inherit` keys, `sequence` keys, the `deform` keys of clipping polygons, paths and bounding boxes, and `rgb` and `alpha` where one slot has both. The five examples lose one of them, the `deform` keys of the clipping polygon in the tank's `shoot` | Spine motion, 2026-12-26 |
| L-E23 | Spine import: a transform constraint has one mix for x and y and one for scaleX and scaleY. When Spine's two differ, both get the one for x, with a warning. A Spine file with a `local` or `relative` transform constraint is refused as a whole, with a message | Spine motion, 2026-12-26 |
| L-E26 | A Spine atlas with stripped whitespace (`offsets:`) is imported as if nothing had been stripped, without a message. It needs the original size and offset in `.matl`, the loader, the C struct and `mesh_uv`, and region quads cut to the packed rectangle. None of the five example atlases uses it | drawing fixes, 2026-12-25 |
| L-E27 | **A thin dark line around untrimmed art with linear filtering.** The transparent pixels of a packed page are black, and linear filtering mixes them into the edge: 1.5 % of the pixels of a packed test atlas, 0.0 % with nearest filtering or with `trim` | drawing fixes, 2026-12-25 |
| L-E28 | The PSD import reads no opacity, clipping, blend mode or layer effect, neither of a layer nor of a group. `clipping-grouped.psd` of psd-tools differs from its flattened picture in 99 % of its pixels for that reason | drawing fixes, 2026-12-25 |
| L-E32 | **A broken file can still read past an array or cast a number out of range.** Found by reading 9,652 randomly broken files with ASan and UBSan; all of it is older than the drawing fixes. A path vertex near 1e30 makes the path length infinite, and `sample_path_distance` reads one sample past the end. `parse_index_array` and both `validate_format_version` (`.mskl`, `.matl`) cast a number to an integer before they check its size. A PSD layer or mask can no longer claim more pixels than its data holds; PackBits still lets a file expand to about 300 times its size, as a blank layer does | drawing fixes, 2026-12-25; PSD masks, 2026-12-26 |
| L-E33 | An edit by `marrow` that arrives while the person works is easy to miss: the faint status text says so until the next action replaces it, then only the undo label and a row in the Agent panel, which is hidden by default. Nothing counts such edits. Whether that is notice enough, and whether three seconds without input is the right rest before the view follows, is for the owner to judge | `marrow` with an open editor, 2026-12-25 |
| L-E34 | `marrow` can answer `editor_closed` although the edit took effect: when `.marrow-backups/` is deleted, or can no longer be written, between the editor taking the edit and answering, with unsaved work in the editor (the edit is in the editor; in the second case the answer takes 30 s); and when the editor dies between its save and its answer while another program replaces the file (the edit is among the backups) | `marrow` with an open editor, 2026-12-25 |
| L-E35 | A long `run` against a person who keeps editing is likely to find the project changed each time, and fails after three attempts with `project_changed_in_editor` | `marrow` with an open editor, 2026-12-25 |
| L-E36 | Each request costs the editor about 0.1 s per 2 MB of project text in the default, unoptimized build, during which its window stands still | `marrow` with an open editor, 2026-12-25 |
| L-E37 | Edits, a changed project file and a changed rig wait while the person uses a control of the editor. A field, drop-down or colour picker that was left open closes once something has waited and nobody has touched keyboard or mouse buttons for ten seconds. What was typed counts, as after a click elsewhere, except in an editor that draws nothing, such as a minimized one: a number that counts only once it is entered (a vertex weight, Clip Duration) is dropped there. Until the next click the keyboard then does nothing but save, because the keys would be shortcuts. A number field also gives its number up when another window gets the focus, so whoever wants to paste a number has to copy it first. Whoever types without such a pause, or holds a mouse button, leaves agents at `editor_busy` after their 30 s | `marrow` with an open editor, 2026-12-26 |
| L-E38 | **Some masks refuse the whole PSD**, by the name of the layer or group: one with a feather, one of two masks with a density below 100 %, an inverted one, and a vector mask in a file saved without "Maximize Compatibility". A Gaussian with sigma equal to the feather would come within 4.5 levels of Photoshop; [the rest cannot be read from the file](psd-layer-masks.md) | PSD masks, 2026-12-26 |
| L-E39 | The mask of a PSD group is multiplied into each of its layers, because the rig has no picture of the whole group. Where that mask is partial, a value `m` between 0 and 1, and two layers of the group overlap, the lower one shows through by `m x (1 - m)` of the difference between its colour and what lies behind the group, at most a quarter. Derived, not measured | PSD masks, 2026-12-26 |
| L-E40 | A fill layer of a PSD that has no pixels of its own (a colour, gradient or pattern over the whole canvas) is left out without a message, with or without a mask: 24 shown layers in the files of psd-tools | PSD masks, 2026-12-26 |
| L-E41 | **The PSD import reads only the old name of a layer, not its Unicode name (`luni`).** The old one is in the code page of the system that wrote it, so a Korean or Japanese name goes into the `.mskl` and `.matl` as bytes that are not UTF-8. Of 203 layers with a name beyond ASCII in 1,376 files, 6 have UTF-8 there and 24 question marks. Older than the masks. Reading `luni` instead changes the identity of such layers for a reimport | PSD masks, 2026-12-26 |
| L-E42 | The editor keeps the tracks of IK and transform constraints and of the dark slot color through every edit, rename and export, but shows them nowhere: they have no rows in the dopesheet, and `timeline.keys` does not list them. They can only be changed in the Spine file or in the `.mskl` | Spine motion, 2026-12-26 |
| L-E43 | The editor and its operations show neither the `order` of a constraint nor the `space` of a transform constraint. A constraint that is made there counts as order 0, so in an imported Spine rig it is solved with Spine's first constraints, not after them, and a new transform constraint mixes local values. Both members can be written in the `.mskl` and stay through edits | Spine motion, 2026-12-26 |
| L-E44 | Spine import: IK takes the farthest child as the tip of a bone without a `length`; in Spine such a bone has no tip. So a one-bone IK constraint with `stretch` or `compress` scales that bone in Marrow and leaves it alone in Spine, and a chain that ends in one bends differently. None of the five examples has such a constraint | Spine motion, 2026-12-26 |
| L-E45 | Spine import: a color key has one curve in Marrow and one for each component in Spine. The light color is at most 0.6 of 255 off in the examples, the dark color not at all | Spine motion, 2026-12-26 |
| L-E46 | Spine import: a deform key has one offset for a vertex in Marrow and one for each bone that carries it in Spine. The import writes the offset that is right in the setup pose. In other poses a vertex is at most 0.32 units (owl) and 0.44 units (spineboy) off | Spine motion, 2026-12-26 |
| L-E47 | Spine import: a deform track has a skin in Spine and none in Marrow. Where another skin has a different mesh of the same slot, name and number of vertices, or one with keys of its own, the tracks of that name are dropped with a diagnostic (`deform_track_ambiguous_across_skins`). None of the five examples has such a mesh | Spine motion, 2026-12-26 |
| L-E48 | Spine import: a weighted clipping polygon is flattened to its setup pose, so it does not follow its bones. The tank's polygon, which has deform keys as well (L-E21), changes 1.5 % of the pixels of `shoot` at 0.2 s | Spine motion, 2026-12-26 |
| L-E49 | Spine import: a vertex keeps its four strongest bones, with a diagnostic (`weighted_mesh_pruned`). A vertex of spineboy's head is up to 3.2 units off for that reason (`portal` at 2.05 s), one of raptor's body 1.4 units (`jump` at 0.3 s) | Spine motion, 2026-12-26 |
| L-E50 | Spine import: a key holds only control times inside its segment. A curve of a bone key with one outside is therefore cut into several keys, and where its time runs back the value jumps at a stepped key of 0.00001 s (`bezier_time_turns_back`: one key of raptor, two of spineboy). In the editor the two keys of a jump lie on one spot; to move the jump, both have to be selected. They have to stay more than two millionths of a second apart, so all keys of raptor's `roar` or spineboy's `jump` can be scaled to a fifth of their time at one go, no less. `death` stops at 0.56: two keys next to its jump are 0.0018 s apart, and these have to stay 0.001 s apart as usual. A control time less than 0.001 s outside counts as rounding and is moved, which puts one frame of spineboy's `death`, at 0.4667 s, 1.0 units off. Control times of color, deform and constraint keys are always moved, and so are those of a bone key without room for a cut, from 0.001 s on with a diagnostic (`bezier_control_points_clamped`) that none of the five examples gives | Spine motion, 2026-12-26 |
| L-E51 | A key of a bone may have a curve of its own for y (`curve_y`). The editor keeps it through every edit, save and export but does not show it: the graph and the key list show the curve of x, and a curve that is set there or by an operation is for both axes. `timeline.keys` lists it as `interpolation_y` | Spine motion, 2026-12-26 |
| L-E52 | `marrow` prints a name that is not UTF-8 as the bytes that the file holds, so its line is then no valid JSON. `marrow mcp` repairs its own answers (U+FFFD for each such byte). Such names come from a PSD (L-E41) | `marrow mcp`, 2026-12-26 |
| L-E53 | A track whose only key sits at time 0 and equals the setup is dropped when a rig is loaded (`prune_constant_timelines`). On an upper layer such a key should cover the layer below, which now shows through. A key that differs, or a second one, keeps the track. No track of the five Spine examples is dropped | Spine motion, 2026-12-26 |

## F — permanently open

| L# | Limitation | Recorded by |
|---|---|---|
| L-F1 | MAR-180's "rebases every relative path" quantifies over a set the program cannot enumerate: `preserved_root` is by definition what the code does not understand. **It must not be written up as "six families, done"** | 180, 190 |
| L-F2 | Nothing is persisted — a diagnostic is recomputed on demand, and a project opened, inspected and closed leaves no trace of what was found | 186 |
| L-F3 | No `fsync`. A crash between the temporary and the rename leaves one orphan `*.tmp.*`, beside the project and beside `editor-settings.json` alike | 180, 183, 190 |

## G — human or hardware required

| L# | Limitation | Recorded by |
|---|---|---|
| L-G2 | The MCP client half was run by hand and not in CTest. **Closed by `marrow mcp`**: the Python server and its client are gone, and `marrow.mcp` tests the new one. What stays open of the socket is L-G8 | 185, 189, 191, closed 2026-12-26 |
| L-G3 | A process without GPU access, as in some sandboxes, cannot create a Metal device: `marrow render` then answers `render_unavailable`, and `marrow_renderer_sample` needs `--skip-render`. This row used to say so of the whole host; measured on 2026-12-25, both draw offscreen here | 191, corrected by `marrow render` |
| L-G4 | A real cross-device rename needs a second volume; this machine has one | 180, 189 |
| L-G5 | The interactive frame body and the window host need a real display session; `run_headless_smoke` returns before a window host is created | 182 |
| L-G6 | How fast an editor answers `marrow` was measured after it had been covered, hidden or minimized for three minutes, not for hours. If macOS then slows its loop to a second or more (App Nap), the editor should tell the system that it is serving (`NSProcessInfo beginActivityWithOptions`, in `macos_app_focus.mm`). Until then the 30 s wait covers it, and only `--lock-wait 0` would report `editor_busy` wrongly | `marrow` with an open editor, 2026-12-25 |
| L-G7 | The locks and the folder between `marrow` and the editor were built and tested on macOS only. Their code for Windows and Linux was never compiled | `marrow` with an open editor, 2026-12-25 |
| L-G8 | No test drives the agent socket of the real editor window from end to end. `marrow.agent_socket_transport` and `marrow.editor_text_fields` cover the socket without one | `marrow mcp`, 2026-12-26 |
| L-G9 | `marrow mcp` was built and tested on macOS only. Its code for Windows was compiled with MinGW, and the one for Linux against glibc and musl, but neither was ever run. On Windows, first try a project path outside ASCII: it depends on how `main` reads its arguments there | `marrow mcp`, 2026-12-26 |
| L-G10 | `marrow mcp` was tried in one application, Claude Code 2.1.358, run from the command line with Haiku 5.5: it used all four tools correctly at the first try, saw the four pictures of a render (640 pixels, together 600 kB), renamed an animation to a Korean name and took that back. Claude Desktop and others were not tried. How Claude Code counts a picture against `MAX_MCP_OUTPUT_TOKENS` was not measured. If an application refuses the pictures as too large, `kAttachedImageBytes` in `mcp.cpp` is the number to lower | `marrow mcp`, 2026-12-26 |

## I — deliberate decision, recorded so it is not re-litigated

| L# | Decision | Recorded by |
|---|---|---|
| L-I1 | `weights.uncanonicalizable` has no repair. Normalization is precisely what cannot fix it, which is why its `safe_fix_id` is deliberately absent | 186 |
| L-I2 | The orphan-weight-target supersession hides real weight problems on an orphaned edit until the orphan is fixed — the weights are dead data the runtime never sees | 186 |
| L-I3 | Fixing an orphan overlay can **create** a stale-preview issue, and both polarities are asserted | 186 |
| L-I4 | An oversized on-disk recent list stays oversized until the next real mutation, because **loading never writes** — cleaning at load would let one unmounted volume delete a user's bookmarks permanently | 183 |
| L-I5 | A native close during a live authoring gesture re-raises the prompt; `absorb_close_request` is deliberately not gated on `authoring_gesture_active` | 183 |
| L-I6 | `AwaitingSave` ignores a close request rather than queueing it — a save in flight must land | 182 |
| L-I7 | A New project created over an existing file, then saved, is recorded in Recents: the arm keys on the create, not on the file's prior absence | 183 |
| L-I8 | A persisted "last used directory" for the chooser is deliberately deferred — a different preference with a different lifetime and failure mode | 183 |
| L-I9 | `--auto-close` bypasses the dirty prompt by design; smokes end on frame count, and any other choice hangs CI | 182 |
| L-I10 | The clipboard cascade fixes all seven families at once, and the copied fragment's own `animation_name` is deliberately **not** rewritten | 185 |
| L-I11 | The review queue is deliberately **not** a diagnostic issue — making it one would move `warning_count` whenever an agent queues a save | 186 |
| L-I12 | MAR-189's AC5 approval clause is read as editor-only; MCP gets no approve tool, following `agent.resume`'s "only the editor can restore access". A stricter reading needs a 67th operation | 189 |
| L-I13 | MAR-189's skins refusal is **unconditional** for a project carrying hand-authored skins on layers the PSD still produces — narrow sense: no remedy exists; wide sense: validation refuses. Both were measured and both are true; they are different senses of "blocked" | 189 |
| L-I14 | MAR-190's staleness digest covers identity and classification only — it is **MAR-189's two-field `identity=change;` list**, not the ten-field tuple MAR-190's design specified, so a provenance edit renaming a stored `slot_name` leaves the modal showing `current_slot: X` while the commit uses `current_slot: Y`. **Inherited deliberately**: a stricter MAR-190-local digest would make the same edit stale on the editor path and not on the agent path, and an inconsistent contract between two entry points is worse than one recorded gap. Raised as a follow-up for the digest's owner | 190 |
| L-I15 | An attachment **key** may name an attachment of a skin that is not active, and shows it; Spine does not. The `mesh_base` skin of `player_idle` and `marrow.runtime_fixture_smoke` depend on it | drawing fixes, 2026-12-25 |
| L-I16 | When a transform constraint acts on a sheared or mirrored bone and a later one moves its parent, Spine 4.2 (`Bone.updateAppliedTransform`) shrinks the bone's y axis by the cosine of the shear, and turns a mirrored bone back. Marrow keeps both. A difference from Spine, not a fault | drawing fixes, 2026-12-25 |
| L-I17 | An edit by `marrow` drops the person's redo steps, as any new edit does. Whoever stepped back only to look loses the way forward when it arrives in that moment | `marrow` with an open editor, 2026-12-25 |
| L-I18 | A `marrow` that is killed after the editor took its request does not stop the edit, as a kill during a save does not | `marrow` with an open editor, 2026-12-25 |
| L-I19 | Every command is one of the editor's 100 undo steps, so 100 single commands push the person's older steps out. `cli.md` tells agents to use `run` | `marrow` with an open editor, 2026-12-25 |
| L-I20 | `marrow undo` restores the project text and nothing else. An edit that also wrote another file, such as a rig or an atlas, would not be taken back whole; none does today | `marrow` with an open editor, 2026-12-25 |
| L-I21 | Whoever deletes the lock files in `.marrow-backups/` while `marrow` edits lets a second edit in beside the first. No edit is lost: the later one is refused with `project_changed_on_disk`, as seen with four agents while about 25 lock files a second were deleted. An open editor makes its lock again within about a quarter of a second, and a command in between works on the file as if no editor were open | `marrow` with an open editor, 2026-12-26 |
| L-I22 | A masked PSD layer keeps its rectangle, so what the mask hides takes room in the atlas: 7 % of the area of the masked layers in the files of psd-tools. In return a changed mask moves no region and no bone | PSD masks, 2026-12-26 |
| L-I23 | The MCP tools can do what `marrow` can and no more. Gone with the Python server are `redo`, `agent.*`, an `import.psd_layers` that waits for approval, the resource `marrow://scene` and the prompt `create-idle-loop`. The first three are still there on the socket | `marrow mcp`, 2026-12-26 |
| L-I24 | `marrow mcp` stops its running commands when its input ends or the client cancels a call. A server ended by a signal leaves them, and they finish by themselves. So does a call that a client gives up without telling the server, as the client of SDK 1 does | `marrow mcp`, 2026-12-26 |
| L-I25 | Marrow follows the curves that were drawn in Spine's editor. Spine's own runtimes play each as ten straight pieces, so in 46 % of the frames of raptor and spineboy, at 60 a second, some bone is more than 0.5 units from where those runtimes show it, and at most 6.6 units | Spine motion, 2026-12-26 |

## The count, and where it disagrees with its own prediction

**131 rows in 8 classes** — A 16, B 19, C 10, D 5, E 44, F 3, G 9, I 25 — since agents
reach a project through `marrow mcp`, a PSD keeps its masks and a rig from Spine moves
as it does there (2026-12-26). That closed L-E29 (masks of a PSD) and L-E22, L-E24,
L-E25, L-E30 and L-E31 (what a rig from Spine lost of its motion and colors). Before,
since `marrow` and an open editor work on one project, it was 113 (B 18, E 34, G 6, I
21), and after the drawing fixes of 2026-12-25 it was 101 (E 29, G 4, I 16). Those
closed L-E17 to L-E19 (upside-down art, regions packed with `rotate`, hidden parts
drawn) and L-G1 (Photoshop's layer order, now in
[psd-record-order.md](psd-record-order.md)). The number of a closed row is not used
again.

At MAR-191 it was **86 rows in 8 classes** — A 15, B 18, C 10, D 5, E 16, F 3, G 5, I 14 —
against a pre-registered **73 in 8 classes** (A 12, B 11, C 9, D 4, E 22, F 3,
G 5, H 7). The prediction was made against **74 bullets in 8 sections**; the
sweep ran against **84 in 9**, because MAR-189 landed in between. Reported as a
disagreement rather than reconciled, per the plan.

Where the two differ, and why:

- **E 22 → E 15 + I 13.** The single largest difference is the class split, not
  a change in what was found. E ∪ I is 28 against a predicted 22; six of those
  are rows the prediction did not enumerate rather than rows invented here.
- **B 11 → 17.** Four rows are new **measurements** MAR-191 made rather than
  inherited: B2, B3 and B4 come out of the severity register, and B1 moves to
  closed. An inventory that only copies forward cannot grow this way.
- **H 7 → 0, and the class is gone.** MAR-189 shipped, then MAR-190 shipped at
  `947191b`, so nothing is prospective any more. Its rows were re-derived against
  the delivered code, as this section instructed, and redistributed: the scrolling
  gap to **A**, P1's ungated negative direction to **B**, the pixel-only staleness
  hole to **E**, and the deliberately-inherited digest scope to **I**. **One row was
  dropped rather than moved** — "a failed rollback is reachable" was read from
  MAR-190's design, and the delivered story measured it and withdrew the disclaimer,
  so it is not a limitation. A prospective row that survives delivery unexamined is
  exactly the unmeasured claim this class was flagged to prevent.
- **C 9 → 10, F 3 → 3, G 5 → 5.** Essentially confirmed.

**The prediction was not falsified so much as superseded by a story landing**,
and the evidence for that reading is that the per-story bullet counts matched it
exactly — 6/12/14/16/9/10/5/2 for MAR-188 down to MAR-181 — with MAR-189's ten
as the entire difference.
