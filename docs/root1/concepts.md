# Marrow Concepts

Marrow splits imported animation content into immutable setup data, mutable instance state, and renderer-facing command data. The separation is intentional: it keeps asset loading cheap to share, playback state cheap to clone, and rendering decoupled from file parsing.

## Data flow

```text
.mskl or .mbin  ->  SkeletonData  ->  Skeleton  ->  PreparedScene / RenderCommandList
                                  \
                                   ->  AnimationState
                                   ->  ParameterState (MAR-126 implemented)

.matl           ->  AtlasData     -------------------------------------------^
.marrow         ->  editor-only source that exports .mskl/.mbin + .matl
```

## `SkeletonData`

`SkeletonData` is the immutable runtime asset created by `load_skeleton_data()`.

It owns:

- Skeleton metadata such as size and default mix duration.
- Bone hierarchy and setup-pose transforms.
- Slots, skins, attachments, constraints, events, and animations.
- Mix definitions used by `AnimationState`.
- Optional parameter, parameter group, parameter shape, deformer, art path, expression, and lip-sync definitions implemented by MAR-122~128. Absent roots behave as an empty model.
- Derived parameter id lookup, dependency bitsets, affected-slot lookup, and deformer graph indices; these caches are not serialized.

Why it exists:

- It is safe to share across many characters.
- It avoids reparsing JSON or binary payloads for every spawned instance.
- It gives both `Skeleton` and `AnimationState` a stable, shared lookup table.

Threading model:

- `SkeletonData` is immutable after load.
- Multiple threads may read the same `SkeletonData` concurrently.

## `Skeleton`

`Skeleton` is the mutable per-instance pose container.

It owns:

- Current local bone poses.
- Computed world transforms.
- Current slot attachment state.
- Current mesh deform state.
- Current draw order.
- Skin selection, attachment playback time, visibility, and update-throttling state.
- Separate per-instance direct and final parameter buffers, parameter revision/dirty state, and evaluated parameter/deformer final-offset caches implemented by MAR-122~128.

Use a `Skeleton` when you need one character instance in the world. If you spawn ten enemies that all use the same rig, you normally create ten `Skeleton` objects that all point at one shared `SkeletonData`.

Threading model:

- `Skeleton` is not internally synchronized.
- Drive one `Skeleton` from one thread at a time.

## `AnimationState`

`AnimationState` is the mutable playback controller that sits beside a `Skeleton`.

It owns:

- Track entries.
- Queueing and crossfade state.
- Mix durations.
- Event dispatch.
- Snapshot and restore support for track state.

`AnimationState` does not store bone transforms itself. Instead, it evaluates timelines against `SkeletonData` and applies the results onto a `Skeleton`.

Parameter modeling follows the same ownership rule: `SkeletonData` stores immutable definitions, while `Skeleton` owns mutable direct and final parameter buffers. `set_parameter_value()` preserves finite raw direct preview input, including fractional discrete and out-of-range clamped input; `parameter_values()` exposes the final value after composition, discrete rounding, and optional clamping. `AnimationState` and the C ABI do not own parameter state.

`ParameterState` is separate from timeline playback. It owns expression activation order, amplitude/phoneme input, and attack/release/smoothing filter state. Its active contract is:

```cpp
parameter_state.update(delta_seconds);
parameter_state.apply(skeleton);
```

Composition order is fixed:

```text
direct preview -> lip mapping override -> expressions by priority/activation order -> discrete round -> optional clamp
```

Typical per-frame flow:

```cpp
animation_state.update(delta_seconds);
animation_state.apply(skeleton);
```

Or, for the common one-state-one-skeleton case:

```cpp
marrow::runtime::update_instance(skeleton, animation_state, delta_seconds);
```

Threading model:

- `AnimationState` is also not internally synchronized.
- Keep one `AnimationState` paired with one `Skeleton` on one thread.

## Editor interaction boundaries

Task #28 keeps viewport and timeline calculations separate from shell input and
session mutation. `viewport_interaction_kernel` and `timeline_model` are private,
data-only targets with no ImGui, Sokol, or `ShellState` dependency. Their focused
tests lock down coordinate/gesture math and timeline identity, collision, retime,
snap, duration, and completion decisions. MAR-165 adds scalar activation and
quantization, deterministic signed/uniform scale snapping, and visible-grid
integer-multiple selection to the UI-free viewport kernel. MAR-166 adds the
inclusive 8px FFD magnetic resolver, magnetic-before-grid precedence, and the
full stable `(slot, optional skin, displayed attachment, vertex)` tie order.

The shell-private controllers own effective-track materialization, live runtime
refresh, transactions, rollback, and zero-or-one history entry. The existing
ImGui files interpret input and draw the result. Normal timeline presentation
uses the runtime-revision/identity keyed cache; add-key and live retime rebuild
tracks directly after mutation so the current frame never reuses invalid row
references.

MAR-167 projects one focused continuous parent row from the effective runtime
animation into a UI-free scalar graph. Bone Rotate, Translate, Scale, and Shear
and Slot light RGBA are supported; FFD and discrete Inherit, Attachment, Draw
Order, and Event rows are explicitly rejected. Every component point reuses the
parent `TimelineKeyRef`, while `selected_keys`, `active_key`, parent-track focus,
and the playhead remain common with the dopesheet. The parent key also owns one
actual outgoing easing shared across its X/Y or RGBA components.

Graph component visibility, active component, Fit state, time/value pan and
zoom, hover, and the runtime-revision/animation/track keyed projection cache are
transient shell state. They are duration-independent and are not serialized or
included in history, dirty state, runtime export, C ABI, or Agent/MCP. Runtime
revision rebuilds the effective projection without retaining runtime pointers;
same-context undo/redo preserves a finite view, while successful project/source
adoption resets the graph state. Graph authoring introduces no parallel
key-writing path: a value drag writes through `offset_keyframe_scalars()` and a
time drag through the dopesheet's `retime_keyframes()`, both inside one
`EditorSession::EditTransaction`. Components the drag does not name, the key
time, and the parent key's single shared outgoing easing are carried through
unchanged, and explicit-duration auto-grow runs inside the same transaction and
the same undo entry. The drag candidate itself holds no transaction, so a press
never blocks another editing surface.

MAR-169 adds easing authoring on the same foundation. The graph writes the
outgoing easing through the additive `set_keyframe_interpolation()` primitive
inside one `EditTransaction`, and that primitive deliberately takes **no**
component argument: the easing is a property of the whole parent key, so a
per-component curve is not merely disallowed but unrepresentable in `.marrow`,
`.mskl`, `.mbin`, and the runtime alike. The pure pointer mapping clamps the
Bezier x control points into `[0, 1]`, which is exactly the invariant both file
loaders already enforce and exactly the condition that makes the runtime's
`X(t) = alpha` inverse well posed; the primitive independently rejects any
out-of-range or non-finite value atomically, testing finiteness before range so
NaN cannot slip through. Finite y overshoot is preserved. The same mutation is
exposed to the Agent registry and the Python MCP facade as
`timeline.set_interpolation`, calling the identical primitive, which is what
makes their behaviour structurally rather than coincidentally the same.

MAR-170 adds six fixed curve presets on top of that primitive without adding an
operation. Linear, Stepped, Ease `[0.25, 0.1, 0.25, 1]`, Ease-In
`[0.42, 0, 1, 1]`, Ease-Out `[0, 0, 0.58, 1]`, and Ease-In-Out
`[0.42, 0, 0.58, 1]` are source constants declared once in
`include/marrow/editor/authoring.hpp`, and the GUI, the Agent, and the MCP
facade all reach them through the same `set_keyframe_interpolation()` call, so
`timeline.set_interpolation` simply gained four string tokens. Applying a preset
writes every compatible key in the current timeline selection as one previewed
transaction and one undo entry; the GUI skips easing-free lanes and reports the
count while the Agent still rejects them, because a dopesheet box selection is
built loosely and a scripted selector list is not. Every preset satisfies
`cx2 >= cx1` and `0 <= cy1 <= cy2 <= 1`, so no preset can overshoot — overshoot
remains reachable only through a manual handle drag. The "current preset"
readout is a pure function of the four stored floats, compared bit-exactly in
`float32` with no epsilon and no persisted marker, so it goes `Custom` the
moment a handle drag moves away from a preset and survives undo, redo, and
reload with nothing to invalidate. The remembered default curve that seeds newly
authored Transform, Deform, and Slot Color keys lives in the user-local
`editor-settings.json`, never in the project: it changes no existing data, and
two animators may reasonably want different defaults. Every shell gesture that
authors a key at a time with none takes it — the playhead button, a mesh vertex
drag, a viewport gizmo drag, and the Inspector fields — but the shared
`upsert_transform_keyframe()` and `upsert_deform_keyframe()` primitives never
read a preference themselves. They take the seed as an argument that defaults to
Linear, so the Agent's output stays reproducible on any machine and the
preference module stays as isolated as MAR-156 left it. The seed initializes an
inserted key; a gesture that lands on an existing key leaves its curve alone. Applying a preset does not
change it; only the explicit `Default:` control does.

MAR-171 adds the other half of the pair. A Transform or Slot Color key can
record **curve mode** — project-local authoring intent, stored only in
`.marrow` — saying whether its stored easing is a number the animator put there
(`manual`) or a derived value the editor recomputes from the driver's
neighbouring keys (`auto`). The runtime and both runtime formats only ever see
the resolved easing: `curve_mode` and `curve_driver` never enter `.mskl` or
`.mbin`, and a build that has never heard of them reads the file correctly.
Resolution is eager and transactional — an automatic curve is recomputed inside
the very transaction that moved its neighbours, so one edit remains one undo
entry and a saved project never disagrees with its own export. The interpolant
is monotone Fritsch–Carlson, whose normalization produces `cx1 = 1/3` and
`cx2 = 2/3` identically rather than by clamping; the same algebra keeps `cy`
inside `[0, 1]`, so an automatic curve can never overshoot and overshoot stays
reachable only through a manual handle drag. Writing any absolute easing — a
handle drag, a preset, the numeric inspector, or the Agent — demotes the key to
manual, and the rule lives inside the one primitive that writes an absolute
easing so no caller can forget it.

MAR-172 gives a **lane** the same kind of project-local intent. A looping
`TrackEntry` wraps `track_time` modulo `AnimationData::duration()`, which is the
explicit duration when one is authored and the last-key time otherwise, and
sampling a continuous timeline past its last key holds that key's value. So a
clip whose duration is 1.5 s and whose `spine` rotate lane ends at 1.0 s holds
that last pose for half a second and then snaps back to the pose at time zero —
the pop every animator hand-fixes by copying the first key to the end of the clip
and re-copying it every time the first key changes. A lane can now be opted in to
**loop synchronization**, after which the editor guarantees, on every
transaction, that the lane carries exactly one managed key at the explicit
duration whose value and easing record are a bit-exact copy of that lane's key at
time zero. The prerequisites are exactly an *explicit* duration and a key at time
zero: with an inferred duration the boundary key would define the duration that
defines the boundary key, a recursion with no fixed point, and without a key at
time zero the boundary would mirror a key whose own time is arbitrary. The
managed key's identity is derived — it *is* the key at the duration — so nothing
can carry a stale marker through a copy, a paste, or a retime, and the flag
itself is one `.marrow`-only boolean that never reaches a runtime file. The
boundary key does reach it, as an ordinary keyframe, which is the whole point.

MAR-173 adds the one timing edit that is not a translation. Every other timing
operation moves keys by one shared delta; **scaling** moves each key by a delta
proportional to its distance from a pivot, and that pivot is never a free
parameter — it is always the *opposite edge of the selection's own time range*,
named by an enum rather than passed as a time, so a caller cannot ask for
something the operation does not mean. Every selected key lands at
`pivot + (time - pivot) * scale` for one finite, strictly positive ratio, which
makes the pivot key bit-identical by IEEE-754 rather than by tolerance and is
what lets a live drag compose its ratio incrementally without drifting.
**Scaling rejects where retiming clamps**, and the difference is not an
oversight. A clamped translation still delivers a translation, just a shorter
one; a clamped scale would have to either stop every key at the first collision,
producing a ratio the user did not choose and cannot see, or move keys by
different ratios, producing something that is not a scale at all. So a
projected pair falling closer than its family's minimum separation — including a
selected key intruding on an unselected neighbour — rejects the whole call and
names the pair. The threshold is `min(spacing, original_gap)` rather than a flat
millisecond, which says exactly what is meant: a gap that satisfied the spacing
must still satisfy it, and a gap that was already tighter must not get tighter,
so an imported timeline already carrying a sub-millisecond gap stays editable.
One such gap may get tighter: a jump, which is a stepped transform key less than a
millisecond before the next one, as the Spine import writes it. It shrinks with the
keys around it for as long as its two times can be told apart. Otherwise no clip
with a jump could be made shorter.
The same principle turns MAR-172's loop pin into a rejection here: pinning one
key while the rest scale would produce a shape that is not a scale for any
ratio. Tied event keys move together as a consequence of the mapping being a
function of time, not as a defensive loop, and a selection naming only part of a
tie is rejected by name rather than silently widened. Rejection is per *call*,
not per gesture: a drag that crosses a collision on its way somewhere legal
holds its last accepted shape and explains why, because dragging a scale handle
inward and back out again is ordinary and killing the drag there would lose the
edit.

Viewport snap settings are optional project metadata, not user preferences or
runtime data. The controller reads them directly from the active
`EditorSession`, while live Alt and platform Cmd/Ctrl state flows only through
the current gesture update. Settings edits use project-only transactions;
translate/rotate/scale and attachment-local FFD gestures keep their existing
project/runtime/preview transaction and one-undo boundary. FFD candidate
collection is shell-private: it snapshots finite vertices from positive-alpha
displayed meshes, excludes selected active-scope members, and reprojects the
snapshot through the current layout on every update so camera changes can add
or remove on-canvas candidates without changing project state.

## Renderer handoff

The renderer layer does not load animation files directly. It consumes the current `Skeleton` pose plus atlas metadata.

### `AtlasData`

`AtlasData` is the immutable `.matl` payload. It resolves:

- The atlas image path.
- Texture dimensions.
- Sampling and wrapping hints.
- Region rectangles and origins.

### `PreparedScene`

`prepare_setup_pose_scene()` converts the current skeleton pose plus atlas metadata into a renderer-friendly description:

- Region attachments with world-space quad data.
- Dynamic mesh attachments with GPU skinning payloads.
- Clip attachments and ordered clip/draw events.
- Bone palette data and atlas presentation metadata.

The implemented parameter contract preserves animation FFD as a separately observable layer and gives renderer preparation a final attachment-local accessor. The fixed mesh order is:

```text
setup/linked-mesh resolution -> animation FFD -> normalized_override -> additive_clamped -> deformer -> GPU skinning
```

`current_mesh_vertex_offsets(slot)` stays animation-FFD-only. `current_final_mesh_vertex_offsets(slot)` supplies the attachment-local result used for mesh preparation and the existing weighted GPU skinning path.

ArtPaths are skeleton-local root overlays, distinct from constraint paths. Preparation applies the instance's global x/y scale (including mirroring), then appends them in JSON declaration order after slot draw and clipping events. Stroke-only skeletons use the atlas-free `prepare_setup_pose_scene(skeleton)` overload; a document with atlas-backed attachments still requires atlas data, including after a cached attachment or skin change.

### `RenderCommandList`

`build_render_command_list()` converts a `PreparedScene` into a more compact GPU submission package:

- Packed vertices and indices.
- Clip command buffers.
- Projection matrix.
- Bone palette floats.
- Batch-break metadata such as texture, blend, clip, and shader splits.

This split lets you choose how far down the renderer stack you want to integrate. Tools and debug UIs may stop at `PreparedScene`; engine backends usually consume `RenderCommandList`.

### GPU host ownership

`RenderCommandList` does not own a window, main pass, or presentation. The
pass-free Sokol scene renderer preflights all current/onion command lists,
grows streaming buffers deterministically, and submits only inside an already
open pass. `marrow_renderer_core` owns the one `sokol_gfx` implementation per
executable.

The standalone `DemoShell` adapter obtains its window, swapchain, pass, and
commit from `sokol_app`/`sokol_glue`. The editor instead obtains a Metal or
GLCORE swapchain from its private SDL3 host, renders its 1x offscreen viewport,
then submits `sokol_imgui` to the main pass. Consequently `marrow_editor` stays
UI-free, and the editor executable must contain no `sapp_*` or `sglue_*` symbols.

Editor pointer coordinates are logical SDL coordinates. Offscreen attachments
and swapchains use drawable pixels, and texture presentation uses the active
backend's `origin_top_left` feature rather than a GL-specific UV assumption.

## Why `.marrow` is separate

`.marrow` is the editor project format, not the runtime playback format.

It keeps:

- References to runtime assets.
- Authoring-only viewport and note state.
- Optional viewport snap metadata; absent projects keep all domains default-off.
- Unexported timeline, mesh-weight, constraint, and atlas-pack edits.
- Optional `parameter_model` source data for parameters, groups, blend shapes, deformers, art paths, expressions, and lip-sync mappings.
- Lossless unknown additive fields inside `parameter_model`; a completely empty model is omitted on save.

The editor export step merges that authoring data into runtime-ready `.mskl` or `.mbin` plus `.matl` outputs.

Direct parameter preview is not authoring source. Slider/numeric preview and agent `parameter.set` are undoable but non-dirty and are never serialized or exported.

## Rule of thumb

- Share `SkeletonData` and `AtlasData`.
- Instantiate `Skeleton` and `AnimationState`.
- Rebuild renderer input from the current `Skeleton` pose every frame.
- Treat `.marrow` as source and `.mskl`/`.mbin` + `.matl` as shipped runtime assets.
- Keep parameter/deformer data Maroow-native; do not represent it as Live2D Core compatibility or proprietary Live2D file loading.
