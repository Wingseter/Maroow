# Code facts

Measured facts that are **not** discoverable by reading the build files or the
source. Each was established by building or running, not by inference.

`file:line` anchors date from the story that recorded them, so search for the
symbol instead. In particular, `project.cpp` has since been split into
`project_parse`, `project_serialize`, `project_validation`, `project_overlay`,
`project_runtime`, `project_json` and `project_io`.

## Adding a value to an enum: the compiler helps with switches and nothing else

**`-Wswitch` is ON, by default, with no flag.** `grep -rn
"Wall\|Wswitch\|Wextra" CMakeLists.txt` returns **nothing**, and `-Werror`
appears once at `:352` scoped to `marrow_constraint_warning_check` — from which
it is natural, and **wrong**, to conclude that adding an enum value produces no
diagnostics. Clang enables `-Wswitch` without `-Wall`. MAR-185 settled this by
adding a throwaway `TimelineKeyKind` value, deleting **every** object file and
rebuilding **all** targets: **25 warnings** (18 `authoring.cpp`, 6
`agent_handlers_editing.cpp`, 1 `timeline_controller.cpp`), against **0** on a
pristine rebuild.

**The probe must build every target, and this is the part that is easy to get
wrong.** MAR-185's first probe used `cmake --build build --target marrow_editor`
and measured 24 — it could not see `timeline_key_kind_carries_easing`
(`timeline_controller.cpp`) at all, because that file belongs to
`marrow_editor_shell`. The site was found and fixed anyway, by building the
shell separately, but a probe scoped to one target **understates its own
checklist** and will silently hand the next person a short list. Use:

```
find build/CMakeFiles -name '*.o' -delete
cmake --build build -j8 2>&1 | grep Wswitch
```

**The `/CMakeFiles` in that path is load-bearing, and the unscoped form is a
trap.** `find build -name '*.o' -delete` also deletes **vendored SDL3's**
objects. `libSDL3.a` is then re-created incrementally at **96 bytes / 1 object**,
which produces a link failure and `ctest` **20/22** — with the story's sources
provably untouched. MAR-186's review nearly reported that as a two-test
regression of its own change; deleting `libSDL3.a` and rebuilding restored it to
250 objects and 22/22.

The general lesson is the mirror of one in `verification-lessons.md`: **a RED run is
evidence only once the build is known sound**, exactly as *"no hits is evidence
only once the command is known to have executed."* Both are the same mistake —
trusting an output without validating the harness that produced it — and this
chain has now been bitten by it in both directions.

So, when you add a value to an enum that is switched on:

- **On Clang, every exhaustive `switch` is found for you, in every target you
  build — as a WARNING that does not stop the build.** Add the value, delete
  **all** object files, build **all** targets, and read the warning list. That
  list is complete for switches *only across the targets you actually built* —
  which is why the two "all"s are not decoration. Two qualifiers belong here
  rather than in any one story's section, because this is the paragraph the next
  person will read:
  - **it warns; it does not fail.** Nothing in this tree promotes `-Wswitch` to
    an error. A missed arm ships unless somebody reads the output. The recipe, if
    you want it, is `set_source_files_properties(<file> PROPERTIES
    COMPILE_OPTIONS "$<$<OR:$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_ID:AppleClang>>:-Werror=switch>")`;
  - **GCC enables `-Wswitch` only under `-Wall`**, and this tree passes no
    warning flags at all. A non-Clang build is therefore **silent** about a
    missed arm. Everything measured above was Apple clang; if this project ever
    builds on Linux CI, that silence is what someone will be relying on without
    knowing it.

**Check the number against arithmetic, not just against a second build.** The 25
is self-checking, and the check would have caught the scoped-probe error without
rebuilding anything: MAR-185 named **14** switch arms as deliberately uninverted
and had **11** switch-site inversions, and 14 + 11 = 25. Per file: 18
`authoring.cpp` (12 uninverted + 6 inverted), 6 `agent_handlers_editing.cpp`
(1 uninverted + I16 + the four `selector.kind` sites), 1 `timeline_controller.cpp`
(uninverted). A probe reporting 24 cannot contain all 14 named arms, because
`timeline_key_kind_carries_easing` has exactly one definition and it is in
`marrow_editor_shell` — the documents contradicted themselves before any second
measurement was taken.
- **Nothing else is.** The compiler is silent for **if/else chains**, for
  **`if constexpr` type chains**, and for **fixed-length N-term lists and sums
  that enumerate one entry per family**. In MAR-185 that was **at least
  sixteen** sites — treat any such number as a **floor**, not a total, because
  the only way to find them is to look:

  *Lists and sums:* `rename_all_timeline_edits` (`authoring.cpp:123`),
  `erase_all_timeline_edits` (`:136`), `set_animation_duration`'s fold list
  (`:2076-2098`), `auto_extend_explicit_animation_durations`' fold list
  (`:2164-2180`), `sort_retimed_timelines` (`:1045`), `clipboard_track_count`
  (`timeline_model.cpp:392`), and `copy_selected_timeline_keys`' `loop_sync`
  scrub loop (`timeline_controller.cpp:2160-2172`).
  *Chains:* `write_scalar_component` (`authoring.cpp:451`),
  `timeline_key_selectors_arg` (`agent_handlers_editing.cpp:801`), the easing
  parser (`:1114-1167`), the curve-mode parser (`:1406-1456`),
  `timeline_lane_selectors_arg` (`agent_dispatch.cpp:375`),
  `timeline_key_selector` (`timeline_controller.cpp:971`),
  `visit_editable_timeline_keys` (`:1048`),
  `visit_existing_project_timeline_keys` (`:1102`),
  `add_timeline_key_at_playhead`'s `if constexpr` chain (`:1199`),
  `copy_selected_timeline_keys` (`:2044`) and `paste_timeline_clipboard`
  (`:2184`).

  **Every line number above was re-derived against the committed tree**, after
  three of them were found stale — they had been copied from measurements taken
  before this story's own edits shifted them.

  **Six of MAR-185's biting inversions lived in this class, and review found
  three defects in it that its own author had missed** — every one of them in
  the class the story had itself identified as compiler-blind:
  `clipboard_track_count` (a six-term sum, live: it broke the paste remap in
  *both* directions), `set_animation_duration`'s fold list (latent), and
  `timeline_lane_selectors_arg` (message-only). Sweep this class by hand, every
  time, and prefer a test that exercises the **consumer** of such a list over
  one that reads the list — none of the three would have been found by reading.
- **A warning tells you a site exists, never what the arm should do.** Several
  arms are correct by fall-through and adding them changes nothing observable;
  others are `void` with no trailing statement and silently write nothing.
  Deciding which is which is still manual, and is what a per-site fall-through
  table is for.

Turning on `-Wall`/`-Wextra` tree-wide remains its own piece of work; MAR-185
did not do it.

## `ResolvedTimelineKey::original_time` is the SELECTOR's time, not the stored one

A 1e-6 seam in the timeline authoring layer, and a real one. `resolve_timeline_key`
(`authoring.cpp:202`) carries `selector.time` **verbatim** into
`ResolvedTimelineKey::original_time` in **all seven** of its arms, while
`resolved_stored_key_time` (`:722`) reads
`timelines[timeline_index].keyframes[key_index].time`. A selector only has to
identify a key within `kKeyTimeEpsilon` (**1e-6**), and a shell selector is
built from track rows whose times have been through `float32`, so the two
values legitimately differ — by ~1.5e-9 for `0.1`, and by up to the full 1e-6
in principle.

`scale_keyframe_times` re-reads the stored time deliberately
(`snapshot.original_time = resolved_stored_key_time(candidate, snapshot)`,
`authoring.cpp:2386`)
because it multiplies, and a live gesture re-derives its selectors every frame.
A retime adds one shared delta and does not care. **If you write a new operation
that computes from `original_time`, decide which of the two you actually mean**
— MAR-185's I13 is the inversion that demonstrates the difference is observable
(`0.10000000149011612` and `1.299999974668026` against `0.1` and `1.3`).

## `serialize_project` is NOT bit-exact for doubles that need 17 significant digits

A `.marrow` round trip is **lossy for a double whose shortest round-trip
decimal form needs the full 17 significant digits.** Measured in MAR-186, on
`mesh_base`/`body`/`body_mesh`'s canonicalized weights:

```
saved    : spine=0.74999999999999989 arm_l=0.25
reloaded : spine=0.75               arm_l=0.25
```

Three of the attachment's four vertices drifted this way across
`save_project` -> `load_project`. A value needing fewer digits survives exactly:
the same probe wrote `{spine, 1e-9}` and read back `1.0000000000000001e-09`,
bit-identical, which is why MAR-186's `weights.uncanonicalizable` case is a real
round trip and its sub-tolerance case is not.

**The reassuring half, also measured:** the reloaded values are still
*canonical* (`0.75 + 0.25` is an exact unit sum in descending order), so the
round trip does **not** manufacture spurious `weights.non_canonical` issues.

**The sharp consequence, which is the part that will save someone:** *any case
that authors a 17-digit weight and round-trips it through a file is asserting on
a different value than it wrote.* MAR-186 hit this twice — a one-ULP
perturbation of `1.0` reads back as exactly `1`, and a canonical baseline drifts
— and both would have produced a confidently passing test measuring nothing.
Author such a value **in memory** and say so in the case, or pick a value whose
short form is exact.

MAR-186 did **not** fix this; it is a pre-existing serializer property, recorded
here rather than in that story's section because the next person to hit it will
not be reading about diagnostics.

## `normalize_mesh_weights` does not validate its target, it CREATES one

`ensure_weight_edit` (`authoring.cpp:4503`) looks up
`find_mesh_weight_attachment_edit(skin, slot, attachment)` and, when it misses,
**pushes a fresh `MeshWeightAttachmentEdit` at those coordinates** seeded from
`mesh_weight_edit_from_runtime`. It never cross-checks the target against the
`AttachmentData&` it is handed alongside it, and neither does
`normalize_mesh_weights`, `set_mesh_vertex_weights` or anything else on that
path. Measured in MAR-187 on `mage`/`body`/`mage_body`:

```
CORRECT target -> ok=1 error='' vertex_count=4 affected=1
SWAPPED target -> ok=1 error='' vertex_count=4 affected=1     <- indistinguishable
mesh_weight_attachment_edits: skin='body' slot='mage' attachment='mage_body'
save_project = 1 ; load_project = 1
diagnostics: overlay.orphan_weight_target|body|mage|mage_body
```

The project still saves and loads, and the only symptom is a **brand-new
`overlay.orphan_weight_target` Warning** where a problem was meant to go away.
`AttachmentSelection` is `{slot, skin, attachment}` and `MeshWeightTarget` is
`{skin, slot, attachment}` -- **transposed** -- so aggregate-initializing one
from the other is the natural way to hit this.

**The consequence for a test:** a `!result` assertion, an "the issue
disappeared" assertion, and any assertion on codes, counts or identities ALL
pass under a swapped target. What sees it is the record's own coordinates, or
`changed`. MAR-187's X4 asserts both.

Pre-existing; MAR-187 did **not** fix it, and confined itself to not calling it
wrongly (it builds the target from `OverlayRecordKey`, whose fields are in the
record's own order, and names every field explicitly).

## An identity collision needs a token whose neighbours are unconstrained

MAR-186 escapes `|` and `\` in every identity token, and the reason a collision
is dangerous is that de-duplication cannot tell one from a duplicate and
**deletes** an issue. But a collision is only *constructible* where the
surrounding tokens are free, and that is rarer than it looks:

- each of the seven orphan-animation families has **fixed arity** (transform and
  deform 4 tokens, inherit/slot_color/slot_attachment 3, draw_order and event 2),
  so absorbing a separator into a name changes the arity and the identities can
  no longer coincide;
- the family token is a literal and differs per family, so nothing collides
  across families;
- of what remains, only the **animation** name is unconstrained — a bone or slot
  that does not resolve is a hard runtime load error (see the four
  `skeleton_parse.cpp` rules), and the transform channel is a closed enum.

The one place a genuine collision **can** be built is
`overlay.orphan_weight_target|<skin>|<slot>|<attachment>`, whose three tokens
are all free precisely because an orphan weight target resolves to nothing by
definition and therefore escapes the parser's bone/slot rules entirely.
MAR-186's G12b builds it (`mesh_base`/`body|x`/`ghost_mesh` against
`mesh_base`/`body`/`x|ghost_mesh`) and measured the collapse from two issues to
one. **If you add an identity scheme, ask which of its tokens are unconstrained
before writing the case that proves the escaping works** — MAR-186's first
attempt asserted a count of two on a fixture where the count could never have
been anything else.

## A shell mutation that skips the mirror resync is a use-after-free, and no existing gate could see it

> **Resolved since.** `ShellState` no longer stores these pointers:
> `preview_skeleton()` and `animation_state()` read them from the session on each
> call. What still applies is that the returned pointer is borrowed, so do not
> keep it across a runtime change. The rest of this entry describes the code
> before that refactor.

`ShellState::preview_skeleton` and `ShellState::animation_state`
(`shell_state.hpp:882-883`) are **raw pointers into the session's
`PreviewController`**, which owns both objects as `unique_ptr`
(`session.cpp:217-270`, handed out by `session_shell_binding.hpp:24-31`). Every
path that replaces that controller therefore invalidates them, and
`shell_state.hpp:1105-1106` says so: *"Every path that replaces that runtime must
call it."* About **79** non-smoke shell sites honour it. **Two did not**, both
added by recent milestones:

- `shell_problems.cpp` — MAR-187's Fix button. `apply_safe_fix` opens a
  transaction carrying Runtime impact (`safe_fix.cpp:292-297`); the commit does
  `preview = std::move(next_preview)` at `session.cpp:1527`.
- `shell_psd_reimport.cpp` — MAR-190's Confirm button. `apply_psd_reimport_review`
  -> `commit_psd_reimport` -> `CommitRun::adopt_runtime_sources`
  (`psd_reimport_commit.cpp:831`) -> `session.cpp:2005`.

**The PSD one is the sharp case, and the reason is frame ORDER.** The modal is
drawn from `draw_project_window`, the **first** window in both frame bodies
(`shell_main.cpp:584`, via `shell_project_panels.cpp:1135`). Timeline, hierarchy,
viewport and inspector all still dereference the aliases later in the SAME frame
— `shell_viewport.cpp` alone at 24 sites. Recovery via
`sync_shell_from_editor_session_if_revised` (`shell_main.cpp:538`) does not arrive
until the **next** frame. Worse, `ShellState::load_result` is a **reference** into
the session (`shell_state.hpp:864`), so it stays fresh while the aliases do not:
`shell_viewport_ui.cpp:1221-1223` pairs `*state->preview_skeleton` with
`*state->load_result.atlas_data.front()` in one expression — a **freed skeleton
against a live atlas**, not merely a stale pair.

**The resync must be UNCONDITIONAL, and `ok` is the wrong gate.** The failure arm
replaces the controller too: `restore_active_transaction` binds a **fresh**
`PreviewController` when the transaction had applied a live refresh
(`session.cpp:1284-1299`) and only restores the existing one in place otherwise
(`session.cpp:1301`). Nothing in the result tells the caller which happened.

**Why every gate was blind.** `CheckFrameBodies.cmake` compares the two frame
bodies for the same `draw_*_window` calls — it cannot see inside a handler. The
existing MAR-187 F1 and MAR-190 F1/F2 cases **already clicked both buttons with a
real mouse** and stayed green, because their frame bodies draw only the one window
under test and neither asserted anything about the aliases afterwards. *A case that
performs the triggering gesture is not coverage of the gesture's consequences.*

**The assertion that does work** compares POINTER IDENTITY against the binding's
accessor after the click, rather than dereferencing — reading through a dangling
pointer is UB that usually happens to pass, which is how this shipped:

```
state.preview_skeleton == EditorSessionShellBinding::preview_skeleton(state.session)
```

**And it is vacuous unless the alias is non-null first.** MAR-190's block opens
the session with `state.session.open(...)` directly, bypassing the shell's
`open_project`, so `adopt_session_project_into_shell` — the only path that
assigns the aliases — never runs and both stay `nullptr`. The assertion then
compares `nullptr` against a pointer: it still reddens for a MISSING sync, but it
cannot see a STALE one, and its own failure message is a lie. The block now calls
`sync_shell_from_editor_session` during setup, exactly as MAR-187 F1 already did
at `shell_smoke_frames.cpp:1967`. Measured both ways: with the alias null the
probe read `alias_before=0`; with the setup sync it reads two genuinely different
non-null pointers across the commit.

**Known remaining gap, deliberately not closed here.** `shell_asset_watch.cpp` is
the *other* `adopt_runtime_sources` caller and it does four things the Confirm path
still does not: it resets `viewport_ffd_selection`, `viewport_ffd_box_selection`
and `viewport_box_selection` (`:177-179`, under the comment *"A source adoption
can reorder or move bones"*) and calls `reconcile_selection_to_runtime` and
`reconcile_hierarchy_anchor_to_runtime` (`:180-185`).
`sync_shell_from_editor_session` performs none of them. That is **index staleness,
a different defect class from the use-after-free** — wrong data rather than freed
memory — and it is unfixed.

## An edit replaces the runtime data in the middle of a frame

A panel takes `*load_result.skeleton_data` by reference, draws a widget, the widget edits
the project, and the rest of the panel reads on from what the session has replaced. Two
panels crashed on it (the drop-down "Event" of an event key, "Add IK Constraint").

`EditorSession` therefore keeps every replaced version, with its posed skeleton and
animation state, while `keep_replaced_runtime` says so: `tick_live_project` frees them when it
begins, keeps none for the batches it runs, and switches the keeping on for the frame that
follows. A command-line host never calls it and keeps nothing. References may be held to the
end of the frame, not beyond.

It does not cover `ProjectData`, which is changed in place: a reference to an element of one
of its lists is dead after an edit. Copy the element, or look it up again.

## Four dead symbols were removed; MAR-175's design doc still says one is "retained"

Removed after proving zero references across `src/`, `include/`, `tools/`,
`cmake/` and `CMakeLists.txt`: `agent_dispatch.cpp`'s
`draw_order_edit_from_runtime` (**born dead** at its introducing commit
`480136f` — it never had a caller) and `ensure_mesh_weight_edit`;
`AnimationState::advance_entry` and `AnimationState::prune_mixing_from`;
`Skeleton::apply_display_state`; `editor::timeline_lane_kind_from_token`. Also
`ShellState::saved_project_snapshot` (3 writes, **0 reads**, and its removal drops
a redundant whole-project `serialize_project()` per save that
`session.cpp:2069` had already performed) and `PsdReimportReview::staging_root`
(7 writes, 0 reads).

**Two of these are traps for a future agent.**

1. `docs/superpowers/specs/2026-08-30-mar-175-unified-manual-weight-authoring-design.md:568-570`
   says `ensure_mesh_weight_edit` *"is retained and re-pointed at the shared
   converter."* The re-point happened; the retention became an orphan at the same
   commit (`d3a9e75`). **The spec is a dated record and was left as written** —
   do not restore the function to satisfy it.
2. `AnimationState::advance_entry` was not merely unused, it had **drifted**: its
   `mix_time` gate (`entry->mixing_from != nullptr || entry->is_empty`) is close
   to the logical inverse of the live main-loop gate (`current->is_empty &&
   current->mixing_from == nullptr`, `animation_state.cpp:1163-1170`). Three
   different `mix_time` rules lived in that file, one of which never ran. *A
   future mixing fix could have landed in the copy that never executes.*

Deleting private non-virtual members is layout-safe here and was checked, not
assumed: neither `AnimationState` nor `Skeleton` contains a single `virtual`, so
neither has a vtable; there is no `static_assert(sizeof(...))` or `offsetof` on
either type; and `.mbin`/`.mskl` serialize `SkeletonData`, never the runtime
`Skeleton` or `AnimationState`.

## The library's one shell include is gone, and the boundary is now grep-checkable

`agent_handlers_constraints.cpp:2` was the **only** `#include "shell_*"` among the
26 translation units of `marrow_editor`, taken for a single vector-scanning
template. `find_named_constraint` now lives in `src/editor/constraint_lookup.hpp`
under `marrow::editor`. No shell call site changed: all of them sit in
`marrow::editor::shell` and were already unqualified, so enclosing-namespace
lookup finds it. It is deliberately **not** in the public
`include/marrow/editor/constraint_catalog.hpp` — a generic helper used by nothing
outside `src/editor` does not belong on the authoring surface. The boundary is now
one command:

```
for f in $(awk '/add_library\(marrow_editor /,/^\)/' CMakeLists.txt | grep -o 'src/editor/[a-z_]*\.cpp'); do grep -Hn '#include "shell_' $f; done   -> no output
```

Note `constraint_kind_label` stays in the shell and the agent path keeps using
`constraint_family_key` instead: those are **different functions** ("IK"/"Path"
vs the frozen wire spelling "ik"/"path"), not a duplicate pair, and the comment at
`agent_handlers_constraints.cpp:981-983` remains correct.
