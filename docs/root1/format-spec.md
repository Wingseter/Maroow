# Marrow Format Spec

This page documents the implemented Marrow asset formats, the validated MAR-122~128 optional
parameter-model extension, and the independent MAR-156 user-preference document.

## Shared conventions

- Runtime JSON assets carry a root `marrow` string and a numeric `version`.
- The current runtime accepts `.mskl` version `1` and `.matl` version `1`.
- Paths stored inside JSON assets are relative paths unless exported otherwise by the caller.
- The canonical examples live under `assets/fixtures/` and are cross-referenced in [Fixtures](fixtures.md).
- MAR-121 is a done tracking tombstone integrated into MAR-122. Every runtime section added by MAR-122~128 is optional; when absent, loaders behave as if the parameter model were empty.

## `editor-settings.json` v1

Purpose: versioned, user-local editor preferences. `default_curve` is consumed by
MAR-170's remembered default curve; `recent_projects` is round-tripped and its
Recent Projects UI is still future work. This file is not a project or runtime asset and is never embedded in `.marrow`, `.mskl`,
`.mbin`, or `.matl`.

The v1 wire document is:

```json
{
  "version": 1,
  "default_curve": "linear",
  "recent_projects": []
}
```

- `version` is required and must be the exact integer `1`.
- `default_curve` accepts `linear`, `stepped`, `ease`, `ease_in`, `ease_out`, or
  `ease_in_out`. A missing, non-string, or unknown token falls back to `linear` without affecting
  other fields.
- `recent_projects` is an ordered array of path strings. A missing or non-array field falls back to
  an empty list; non-string and empty entries are skipped independently. MAR-156 intentionally does
  not normalize, canonicalize, de-duplicate, bound, check, or promote these paths. MAR-183 owns
  those Recent Projects policies.
- Supported v1 roots preserve unknown additive fields when known fields are saved. Unknown field
  preservation covers logical JSON values, not original whitespace, key ordering, or number
  spelling.
- First run returns typed Linear/empty defaults without creating the file. Malformed JSON, a
  non-object root, and a missing or fractional version also return usable defaults and a diagnostic
  without automatic repair. An explicit user-triggered save may recover such a malformed document.
- A future integer version returns defaults plus an unsupported-version diagnostic. Normal save
  refuses to overwrite that file so a newer editor's data remains protected. Existing-file read
  failures are likewise non-destructive.

Production path resolution is deterministic:

1. A non-empty absolute `MARROW_CONFIG_HOME` uses
   `<MARROW_CONFIG_HOME>/editor-settings.json` on every platform.
2. macOS uses `$HOME/Library/Application Support/Marrow/editor-settings.json`.
3. Linux uses `$XDG_CONFIG_HOME/marrow/editor-settings.json` when `XDG_CONFIG_HOME` is non-empty
   and absolute.
4. Linux otherwise uses `$HOME/.config/marrow/editor-settings.json`.

Empty variables are treated as unset. Relative `MARROW_CONFIG_HOME`, relative Linux
`XDG_CONFIG_HOME`, relative `HOME`, and a missing required `HOME` are path errors; resolution never
falls back to the current directory. The explicit `PreferenceStore` path constructor is reserved for
isolated tests and tools.

Saving creates the parent directory, writes pretty JSON to a unique same-directory temporary file,
checks write/flush/close, then replaces the destination with one POSIX atomic rename. A failure
removes only that temporary file and leaves the prior destination bytes unchanged. File locking,
multi-process merging, and directory `fsync` are outside MAR-156.

## `.mskl`

Purpose: runtime skeleton document containing setup data, skins, animation timelines, and optional constraint metadata.

Current loader behavior:

- Parsed from JSON when the file extension is `.mskl`.
- Parsed into the same in-memory `SkeletonData` shape that `.mbin` reconstructs.
- Requires `version: 1`.

Top-level keys:

- `marrow`: format family string such as `"1.0"`.
- `version`: integer loader version. Current runtime accepts `1`.
- `skeleton`: object with skeleton metadata.
- `bones`: array of setup-pose bones.
- `slots`: array of slot-to-bone bindings and presentation defaults.
- `skins`: object mapping skin names to attachments.
- `events`: optional array of event definitions.
- `animations`: object mapping animation names to timelines.
- `mixing`: optional animation-state mix table.
- `ik`: optional IK constraint array.
- `path`: optional path constraint array.
- `transform`: optional transform constraint array.
- `physics`: optional physics constraint array.
- `parameters`: optional parameter definition array.
- `parameterGroups`: optional parameter UI/group metadata array.
- `parameterShapes`: optional parameter-driven mesh shape array.
- `parameterDeformers`: optional parameter-driven warp/rotation deformer array.
- `artPaths`: optional renderable stroke/path object array.
- `expressions`: optional expression preset array.
- `lipSync`: optional lip-sync input mapping object.

### `skeleton`

Required fields:

- `name`
- `width`
- `height`

### `bones[]`

Common fields:

- `name`
- `parent`
- `x`
- `y`
- `rotation`
- `scaleX`
- `scaleY`
- `shearX`
- `shearY`
- `inherit`
- `length`

`length` is optional: a finite number, 0 or more. It gives the bone's tip, which IK and
physics constraints use. With a `length` above 0 the tip is the point (`length`, 0) in the
bone's own axes. Without one, or with 0, it is the setup position of the farthest child.

### `slots[]`

Common fields:

- `name`
- `bone`
- `attachment`
- `blend`
- `color`
- `dark`

`attachment` is required; the empty string `""` leaves the slot empty.

### `skins`

Each skin maps slot names to attachment payloads. The current runtime supports:

- `region`
- `mesh`
- `linked_mesh`
- `point`
- `bounding_box`
- `clipping`
- `path`
- sequence playback data on region-style attachments

Common attachment fields:

- `attachment`
- `type`
- `region`
- `parent`
- `skin`
- `deform`
- `vertices`
- `triangles`
- `uvs`
- `weights`
- `points`
- `x`
- `y`
- `rotation`
- `end`
- `start`
- `fps`
- `mode`

Which attachment a slot shows in the setup pose:

- The `default` skin is always active. The setup attachment is shown only if an active
  skin holds an attachment for that slot: one of the same name, or, when that skin has
  none, its only attachment for the slot, which then replaces the art. When several active
  skins match, the last one wins.
- A slot whose setup attachment is empty stays empty, whatever the skins hold, until an
  attachment key fills it.
- A setup attachment that only an inactive skin or only another slot holds is not shown. An
  attachment key may still name one of an inactive skin.
- A setup attachment that no skin holds in any slot, as in a rig without skins, draws the
  atlas region of that name, unless an active skin replaces it as above.

`uvs` holds one `u`, `v` pair per vertex, from 0 to 1, measured from the top left corner of
the upright region image with `v` pointing down. World y points up, so a vertex at the top
of the art has the smaller `v`: a quad that lists its corners as bottom left, bottom right,
top right, top left has the `uvs` `[0, 1, 1, 1, 1, 0, 0, 0]`. The `rotate` of the region is
applied when drawing and is never part of the `uvs`.

### `animations`

The runtime currently supports timeline families for:

- Bone rotate, translate, scale, shear, and inherit.
- Slot attachment, slot color, and slot dark color.
- Mesh deform.
- The values of IK and transform constraints.
- Draw order.
- Events.

Each `animations.<name>` object may also carry an optional `duration` number in seconds. This is
the authored clip boundary rather than another timeline:

- The value must be finite, non-negative, and no shorter than the animation's inferred duration.
- Inferred duration is the greatest last-key time across bone rotate/inherit/translate/scale/shear,
  slot attachment/color/dark color, mesh deform, IK and transform constraint, draw-order, and event
  timelines.
- A pose-identical single key at a non-zero time still authors that timeline boundary and contributes
  to inference; constant-timeline pruning is limited to identity keys at time zero.
- Validation compares the stored runtime timing values exactly; it does not apply an epsilon,
  clamp the value, or silently replace it with `max(duration, inferred)`.
- JSON duration values are normalized to the same float32 animation-time representation as key
  times. Values outside that runtime range are rejected, and a literal equal to its last key stays
  exactly equal after both values enter runtime storage.
- When `duration` is absent, the effective clip boundary is the inferred duration. An empty clip
  therefore has an effective duration of `0`; an empty clip with an explicit zero or positive value
  uses that authored value.
- A duration longer than the last key holds the final sampled pose until the explicit boundary.
  Looping, completion callbacks, queue promotion, reverse playback, events/root motion, and state
  restoration all use that effective explicit-or-inferred boundary.

This optional field is additive: `.mskl` remains version `1`, older assets retain last-key fallback,
and the C ABI v1 exposes no new field or function.

Keyframe fields vary by timeline type but always include `time` and may include `curve` for interpolation. Supported `curve` encodings are:

- `"linear"`
- `"stepped"`
- `[cx1, cy1, cx2, cy2]`

Both the `.marrow` and `.mskl` loaders reject a cubic curve whose `cx1` or `cx2`
falls outside `[0, 1]`, because that range is what makes the runtime's
`X(t) = alpha` inverse single-valued. The editor's authoring path guarantees the
same predicate: the graph clamps a dragged x control point into `[0, 1]` and the
shared authoring primitive rejects any out-of-range or non-finite value
atomically, while `cy1` and `cy2` allow finite overshoot outside `[0, 1]`. All
six fixed MAR-170 curve presets satisfy this by construction, before and after
`float32` narrowing, and none of them overshoots, so overshoot remains reachable
only through a manual handle drag. Every MAR-171 **automatic** curve satisfies it
by construction too, and for a stronger reason: normalizing a cubic Hermite
segment to the unit square produces `cx1 = 1/3` and `cx2 = 2/3` identically, not
by clamping, so `X(t) = t` exactly and the inverse is the identity. The same
algebra bounds `cy1` and `cy2` into `[0, 1]`, so an automatic curve can never
overshoot either. No field and no version changes as a result.

A `translate`, `scale` or `shear` key, in a `.mskl` and in a project, may hold a second curve
`curve_y` in the same encodings. Then y goes to the next key by `curve_y` and x by `curve`.
Without it both go by `curve`. The editor sets one curve for a key and removes `curve_y` then.

A value jumps where a stepped key lies right before another key. The Spine import writes such a
key where the time of a Spine curve runs back. It lasts 0.00001 s, or a millionth of its time
where that is longer.

#### Slot color tracks

`slots.<slot>` in an animation may hold two color tracks. A `color` key has `r`, `g`, `b` and
`a` from 0 to 1. A `dark` key has `r`, `g` and `b`, the second color of the two-color tint:

```json
"animations": {
  "shoot": {
    "slots": {
      "smoke": {
        "color": [{ "time": 0, "r": 1, "g": 0.8, "b": 0.4, "a": 1 }],
        "dark": [
          { "time": 0, "r": 0.4, "g": 0.1, "b": 0, "curve": [0.25, 0, 0.75, 1] },
          { "time": 0.5, "r": 0, "g": 0, "b": 0 }
        ]
      }
    }
  }
}
```

The numbers of a key go to the next key by its one `curve`, and both tracks mix alike between
animations and layers. A slot can have a `dark` track only when it has a `dark` color in its
setup; otherwise the load fails.

#### Deform tracks

`deform.<slot>.<attachment>` in an animation holds the deform keys of a mesh. The `vertices` of a
key are one x and y offset for each vertex, in the axes of every bone that carries the vertex.
The track has no skin: it moves the mesh of that slot and name in each skin, and the linked
meshes that take its deform keys, as long as they have as many vertices as the keys. An
attachment of that name with another number of vertices stays as it is.

#### Constraint tracks

`ik` and `transform` in an animation hold the tracks of the constraints of that kind, by name:

```json
"animations": {
  "jump": {
    "ik": {
      "front-foot-ik": [
        { "time": 0, "mix": 1, "curve": [0.25, 0, 0.75, 1] },
        { "time": 0.4, "mix": 0, "bendPositive": false }
      ]
    },
    "transform": {
      "board": [{ "time": 0, "translateMix": 1 }]
    }
  }
}
```

An IK key may set `mix`, `softness`, `bendPositive`, `compress` and `stretch`, a transform key
`rotateMix`, `translateMix`, `scaleMix` and `shearMix`, within the limits of the constraint
itself. What a key leaves out has the constraint's own value at that key. The numbers go from
key to key by one `curve`; `bendPositive`, `compress` and `stretch` hold until the next key. A
name that no constraint of the kind has fails the load, and so does a track without keys.

While animations mix, or a layer has an `alpha` below 1, the numbers mix like a slot color and
the flags switch like an attachment: at the end of the mix. A layer that is limited to some
bones moves a constraint only when it holds all bones of that constraint.

### `mixing`

The current runtime reads:

- `default_mix`
- `entries[]`

Each entry may use:

- `from`
- `to`
- `duration`

The loader also supports wildcard `from: "*"` for "from any animation" behavior.

### Constraint arrays

Optional root arrays:

- `ik`
- `path`
- `transform`
- `physics`

These arrays mirror the runtime structs in `include/marrow/runtime/skeleton.hpp` and are exported directly from editor project edits.

`ik`, `path` and `transform` constraints are solved by rising `order`, a whole number that is 0
when it is left out. Constraints with the same `order` follow each other by kind (`path`,
`transform`, `ik`), then by their place in the array. `physics` constraints come last. Each
constraint sees what the ones before it have moved.

A transform constraint moves its `bones` towards the `source` bone by one mix each,
`rotateMix`, `translateMix`, `scaleMix` and `shearMix`: `pose + (goal - pose) * mix`. A
rotation takes the shorter way. A mix may be any finite number: 0 has no effect, 1 reaches the
goal, -1 goes the same distance the other way. The mixes of `ik`, `path` and `physics`
constraints stay within 0 to 1. `space` says what is mixed:

- `"local"`, the default: the goal is the world position of the source and its local rotation,
  scale and shear, each plus the constraint's `offset`. The offsets `x` and `y` are world axes.
- `"world"`, the rule of Spine, which a Spine import writes: the world transform of the bone
  goes towards that of the source.
  - Rotation: the goal is the direction of the source's x axis plus the offset `rotation`.
    Both axes of the bone turn.
  - Position: the goal is the point `x`, `y` of the offset, measured along the source's axes,
    so it turns and grows with the source.
  - Scale: the goals for the lengths of the bone's axes are the lengths of the source's axes
    plus the offsets `scaleX` and `scaleY`.
  - Shear: the goal for the angle between the bone's axes is the one between the source's
    axes plus the offset `shearY`. Only the y axis turns, and only for a `shearMix` above 0.
  - The offsets `rotation` and `shearY` count the other way where the source is mirrored. The
    offset `shearX` is not used.
  - A way longer than half a turn, for the rotation and for the shear, becomes one turn shorter,
    but only one. What is left can still be longer than half a turn, and a mix takes its part of
    that. An `ik` constraint counts the same way from the rotation of the bone, with all turns
    that its animation has given it.

  Every bone starts from where it stood before the constraint, also below another bone of the
  same constraint. A bone whose parent has a scale of 0 stays as it is.

### Parameter/deformer runtime sections

MAR-122~128 extend `.mskl` without changing `version: 1`. MAR-121 is integrated into MAR-122 rather than implemented separately. Existing assets that omit every field below load with an empty parameter model.

The runtime root sections use these exact names:

- `parameters`: array of parameter definitions.
- `parameterGroups`: array of parameter group definitions.
- `parameterShapes`: array of 1D blend-shape-like mesh deltas.
- `parameterDeformers`: array of warp and rotation deformer definitions.
- `artPaths`: array of renderable stroke objects, separate from constraint path attachments.
- `expressions`: array of named parameter preset definitions.
- `lipSync`: object containing mouth/input-to-parameter mappings.

All seven roots are additive and optional. Empty export sections may be omitted. Their logical content is also carried by `.mbin` v2 through the existing generic JSON-like document payload; there is no parameter-specific binary section or version bump.

#### `parameters` and `parameterGroups`

A parameter definition has this wire shape:

```json
{
  "id": "mouth.open",
  "name": "Mouth Open",
  "min": 0,
  "max": 1,
  "default": 0,
  "type": "continuous",
  "clamp": true,
  "ui_step": 0.01,
  "units": "ratio"
}
```

Fields:

- `id`: stable machine identifier, such as `mouth.open`.
- `name`: display name.
- `min`: minimum numeric value.
- `max`: maximum numeric value.
- `default`: reset value.
- `type`: `continuous` or `discrete`.
- `clamp`: boolean; when true, final composed values are clamped to `min`/`max`.
- `ui_step`: optional editor slider increment.
- `units`: optional display units.

Parameter ids are unique and referenced by id from every other section. `min`, `max`, `default`, `ui_step` when present, and runtime setter input must be finite; `min` cannot exceed `max`.

Runtime setter/composition semantics are exact:

1. `set_parameter_value()` accepts only finite values and preserves that exact value in the direct buffer, including fractional discrete values and out-of-range clamped values.
2. Lip mapping and expression composition operate on those raw direct values.
3. The final buffer then applies C++ `std::round` to `discrete` parameters (halfway values round away from zero).
4. Only `clamp: true` limits the rounded/continuous final result to `[min,max]`; `clamp: false` permits final values outside that interval.
5. A direct-only setter immediately exposes the normalized result in `parameter_values()`; a later `ParameterState::apply()` recomposes from the raw direct buffer.
6. An unchanged final value is a no-op for `parameter_revision` and parameter/deformer dirty state, even when a different raw direct input normalizes to that same value.
7. Reset restores the raw authored default and normalizes the final default through the same round/clamp rules. A missing id or invalid index fails without mutating another value.

A group entry uses:

```json
{
  "id": "face",
  "name": "Face",
  "parameters": ["mouth.open", "mouth.form"],
  "collapsed": false,
  "color_tag": "rose"
}
```

Fields:

- `id`
- `name`
- `parameters`: ordered list of parameter ids.
- `collapsed`: optional default editor collapse state.
- `color_tag`: optional editor color token.
- `exclusive_mode`: optional group interaction mode.

Group ids are unique and every listed parameter must exist. Group order and each group's parameter order are preserved.

#### `parameterShapes`

Each typed 1D shape uses one continuous parameter:

```json
{
  "id": "mouth.open.shape",
  "target_slot": "face",
  "target_attachment": "face_mesh",
  "parameter": "mouth.open",
  "blend_mode": "normalized_override",
  "keyforms": [
    { "value": 0, "vertices": [0, 0, 0, 0] },
    { "value": 1, "vertices": [0, -4, 0, 8] }
  ]
}
```

Fields and validation:

- `id`
- `target_slot`
- `target_attachment`
- `parameter`
- `blend_mode`: `additive_clamped` or `normalized_override`.
- `keyforms`: strictly increasing `value` records. `vertices` is the flat x/y offset array and must exactly match the resolved target mesh offset count.

The parameter is held at the nearest endpoint outside the authored keyform interval and evaluated linearly between adjacent keyforms. Linked meshes use the existing deform-inheritance resolution; incompatible inherited topology fails during loading.

At most one `normalized_override` shape may address a target attachment. It replaces that target's complete animation FFD result. `additive_clamped` evaluates with endpoint hold and adds its result in JSON declaration order. Both outputs are attachment-local.

#### `parameterDeformers`

Common fields are:

- `id`
- `name`
- `kind`: `warp` or `rotation`.
- `parent`: optional parent deformer id.
- `target_slots`: slot ids affected by the leaf output.
- `parameter_bindings`: exact `{ "parameter": id, "axis": token }` records.
- `keyforms`: complete sampled output states.

A warp record uses:

```json
{
  "id": "face.warp",
  "name": "Face Warp",
  "kind": "warp",
  "target_slots": ["face"],
  "parameter_bindings": [
    { "parameter": "face.angle_x", "axis": "x" },
    { "parameter": "face.angle_y", "axis": "y" }
  ],
  "grid_cols": 2,
  "grid_rows": 2,
  "control_points": [-48, -48, 48, -48, -48, 48, 48, 48],
  "keyforms": [
    { "x": -1, "y": -1, "control_points": [-52, -44, 44, -52, -48, 48, 48, 48] },
    { "x": 1, "y": -1, "control_points": [-44, -52, 52, -44, -48, 48, 48, 48] },
    { "x": -1, "y": 1, "control_points": [-48, -48, 48, -48, -52, 44, 44, 52] },
    { "x": 1, "y": 1, "control_points": [-48, -48, 48, -48, -44, 52, 52, 44] }
  ]
}
```

Warp rules:

- `parameter_bindings` contains exactly two continuous bindings: one `axis: "x"` and one `axis: "y"`.
- `grid_cols` and `grid_rows` are control-point counts and are each at least two.
- Base `control_points` is a flat row-major x/y array with exactly `grid_cols * grid_rows * 2` numbers. It must form an axis-aligned rectangular lattice: x and y are each strictly monotonic in one consistent direction, and corresponding row/column coordinates agree.
- Every keyform contains `x`, `y`, and a full control-point array. All Cartesian combinations of the authored x and y coordinates must exist exactly once.
- Each axis uses endpoint hold outside its range and bilinear interpolation inside it.
- A target vertex outside the base lattice is unchanged.

A rotation record uses:

```json
{
  "id": "face.roll",
  "name": "Face Roll",
  "kind": "rotation",
  "target_slots": ["face"],
  "parameter_bindings": [
    { "parameter": "face.roll", "axis": "angle" }
  ],
  "pivot": [0, 0],
  "influence": 0.75,
  "keyforms": [
    { "value": -30, "angle": -20 },
    { "value": 0, "angle": 0 },
    { "value": 30, "angle": 20 }
  ]
}
```

Rotation rules:

- `parameter_bindings` contains exactly one continuous binding with `axis: "angle"`.
- `pivot` is an attachment-local `[x,y]` pair and `influence` is finite in `[0,1]`.
- `{value,angle}` keyforms are strictly increasing by `value`, use endpoint hold outside the interval, and linearly interpolate inside it. Rotation output is attachment-local.

Deformer graph rules:

- The leaf/child output is evaluated first, then its optional parent is applied to that output. Each deformer has at most one parent and only one parent-child nesting level is allowed.
- Missing parents, cycles, and deeper chains fail loading.
- A slot may be assigned to only one leaf chain. Multiple independent deformers on one slot and ancestor/child double targeting are ambiguous and fail loading.
- Parameter dependency bitsets, affected-slot lookup, and final-offset caches are derived runtime data, not serialized fields. Only output depending on a parameter whose effective final value changed is reevaluated.

#### `artPaths`

ArtPath is a separate runtime type from constraint path attachments. A record uses skeleton-local point coordinates:

```json
{
  "id": "brow.stroke",
  "name": "Brow Stroke",
  "parent_deformer": "face.warp",
  "points": [-40, 8, -20, 18, 0, 20, 20, 18, 40, 8],
  "width": 8,
  "color": { "r": 0.16, "g": 0.08, "b": 0.04, "a": 1 },
  "cap": "round",
  "join": "round",
  "parameter_keyforms": {
    "parameter": "brow.raise",
    "keyforms": [
      {
        "value": 0,
        "points": [-40, 8, -20, 18, 0, 20, 20, 18, 40, 8],
        "width": 8,
        "color": { "r": 0.16, "g": 0.08, "b": 0.04, "a": 1 }
      }
    ]
  }
}
```

Fields and rules:

- `id`
- `name`
- `parent_deformer`: optional id applied after keyform interpolation.
- `points`: flat skeleton-local x/y pairs.
- `width`: finite positive stroke width.
- `color`: finite `{r,g,b,a}` components.
- `cap`: `butt`, `square`, or `round`.
- `join`: `miter`, `bevel`, or `round`.
- `parameter_keyforms`: optional object containing exactly one continuous `parameter` and strictly increasing full-state keyforms. Every keyform contains `value`, `points`, `width`, and `color`; evaluation is linear with endpoint hold.

ArtPaths are root overlays drawn after all slot draw and clipping events, in JSON declaration order. They have no slot binding, draw-order field, or clipping behavior. Their points and stroke geometry are skeleton-local, so the renderer applies the instance's global x/y scale (including mirroring) before computing prepared bounds.

The CPU tessellator uses eight segments per semicircle for round cap/join, a miter limit of four times half-width with bevel fallback, and skips consecutive zero-length segments. Fewer than two remaining valid points is invalid. Bounds include half-width and cap extension.

Prepared stroke data becomes ordinary triangles using `kSolidWhiteTextureHandle`, normal blend, and the single-color shader. `prepare_setup_pose_scene(skeleton)` and its cached overload support stroke-only documents without an atlas; atlas-backed attachments without an atlas produce a clear missing-atlas error. The C render-command ABI remains version 1 and unchanged.

#### `expressions` and `lipSync`

Expression records use:

- `id`
- `name`
- `targets`: array of `{ "parameter": "...", "value": number }` records.
- `duration`: finite non-negative fade-in and fade-out time.
- `blend`: `additive` or `override`.
- `priority`: integer priority.
- `reset_policy`: `restore` or `hold`.

For `additive`, target values are deltas. For `override`, they are absolute targets. Active expressions evaluate from lower priority to higher priority, breaking equal-priority ties by activation order. Deactivation with `restore` fades out over `duration` and removes the contribution; `hold` retains the final contribution until explicit clear/reset.

`lipSync` has this shape:

```json
{
  "mappings": [
    {
      "source": "amplitude",
      "parameter": "mouth.open",
      "scale": 1.25,
      "bias": 0,
      "attack": 0.02,
      "release": 0.08,
      "smoothing": 0.04
    },
    {
      "source": "phoneme",
      "parameter": "mouth.form",
      "scale": 1,
      "bias": 0,
      "attack": 0,
      "release": 0,
      "smoothing": 0,
      "phoneme_map": { "A": 0.2, "E": 0.8, "O": -0.7 }
    }
  ]
}
```

Mapping rules:

- `source` is exactly `amplitude` or `phoneme`.
- Each target `parameter` appears in at most one mapping; duplicate targets fail loading.
- `scale`, `bias`, `smoothing`, `attack`, `release`, and all phoneme values are finite; time constants are non-negative.
- An unmapped phoneme supplies source value zero.
- Processing order is scale/bias, attack-or-release envelope, then smoothing. Each filter uses `alpha = 1 - exp(-dt/tau)`; `tau == 0` applies its input immediately.

`ParameterState` owns expression activation order, lip input, and envelope/filter state and exposes `update(dt)` and `apply(Skeleton&)`. Audio analysis is outside this format/runtime scope.

#### Composition and observable values

`Skeleton` owns separate direct and final buffers. `set_parameter_value()` preserves the finite raw direct preview input; `parameter_values()` exposes the rounded/clamped final composed value. The full parameter composition order is:

```text
direct preview -> lip mapping override -> expressions by priority/activation order -> discrete std::round -> optional clamp
```

Final local mesh evaluation order is:

```text
setup/linked-mesh resolution -> animation FFD -> normalized_override -> additive_clamped -> deformer -> GPU skinning
```

`Skeleton::current_mesh_vertex_offsets(slot)` remains animation-FFD-only. `Skeleton::current_final_mesh_vertex_offsets(slot)` exposes the final attachment-local offset consumed by renderer preparation. Parameter ownership is not added to `AnimationState` or the C ABI.

These sections are Maroow-native. They are inspired by parameter modeling workflows, but they do not provide Live2D Cubism Core compatibility, proprietary file loading, SDK ABI compatibility, Live2D parameter naming compatibility, or Live2D importer compatibility.

## `.matl`

Purpose: runtime atlas metadata for region lookup and texture presentation.

Current loader behavior:

- Parsed from JSON when the file extension is `.matl`.
- Requires `version: 1`.

Top-level keys:

- `marrow`
- `version`
- `atlas`
- `regions`

### `atlas`

Required fields:

- `name`
- `image`
- `width`
- `height`
- `filter_min`
- `filter_mag`
- `wrap_x`
- `wrap_y`

Optional fields:

- `premultiplied_alpha`

### `regions[]`

Required fields:

- `name`
- `x`
- `y`
- `width`
- `height`

Optional fields, 0 when absent:

- `origin_x`
- `origin_y`
- `rotate`

`rotate` accepts either:

- a number of degrees that is a multiple of 90, counted modulo 360 (`-90` is `270`); any
  other number is a load error, or
- a boolean, where `true` maps to `90` and `false` maps to `0`

Page and image coordinates start at the top left with y pointing down; world y points up.

- `x`, `y` is the top left corner of the region's rectangle on the page.
- `width`, `height` is the size of the **upright** image.
- `origin_x`, `origin_y` is the pixel of the upright image, counted from its top left
  corner, that sits on the slot's bone. The image spans local x from `-origin_x` to
  `width - origin_x` and local y from `origin_y` at its top to `origin_y - height` at its
  bottom.
- `rotate` is the angle by which the upright image was turned **counter-clockwise** before
  it was stored. With 90 and 270 the rectangle on the page is `height` wide and `width`
  high.

A point `u`, `v` of the upright image (0 to 1, from the top left) lies on the page at:

| `rotate` | page x | page y |
| --- | --- | --- |
| 0 | `x + u * width` | `y + v * height` |
| 90 | `x + v * height` | `y + (1 - u) * width` |
| 180 | `x + (1 - u) * width` | `y + (1 - v) * height` |
| 270 | `x + (1 - v) * height` | `y + u * width` |

## `.mbin`

Purpose: compact binary runtime skeleton document for production-style loading.

Current loader behavior:

- Selected automatically by `load_skeleton_document()` and `load_skeleton_data()` when the file extension is `.mbin`.
- Decodes back into the same logical runtime document as `.mskl`.

Binary layout:

1. Four-byte magic header: `MBIN`
2. Varint binary version
3. Varint string-table count + string-table payload
4. Varint boolean count + packed boolean bitfield
5. Encoded JSON-like DOM payload
6. Optional packed animation section for optimized playback

Implemented binary versions:

- `1`: generic document payload only
- `2`: generic document payload plus packed animation section

Packed animation section:

- Four-byte section magic: `AKEY`
- Packed rotate/translate channels
- Quantized keyframe timing and payload data
- Interpolation descriptors

Operational notes:

- The file still preserves the validated runtime document structure.
- Version `2` adds quantized rotate/translate data so the runtime can inspect or use optimized animation playback data without changing the logical skeleton document.
- The generic document payload preserves whether each animation authored `duration` and preserves
  its numeric value within the existing float32 JSON/MBIN round-trip tolerance.
- The `AKEY` packed duration and 16-bit key-time quantization use the effective
  explicit-or-inferred duration. The packed value is never used to infer whether the source authored
  the optional field; authored presence comes only from the generic document payload.
- A rotate or translate track that the packed numbers cannot follow within the tolerances of the
  export, such as one with a `curve_y` or with a jump that packing would move in time, has no
  packed channel. It is read from the generic document payload.
- Use `inspect_skeleton_binary()` or `marrow_inspect --compare` to validate JSON/binary equivalence and packed-animation metadata.

## `.marrow`

Purpose: editor project document that references runtime assets and stores authoring-only state.
User preferences belong to the separate `editor-settings.json`; preference load/save never changes
project serialization, dirty state, history, or project/runtime/preview revisions.

Current loader behavior:

- Parsed from JSON by `load_project()`.
- Uses a root `marrow` string but no separate numeric `version` field today.

Top-level keys:

- `marrow`
- `runtime`
- `editor`
- `snap`
- `loop_sync`
- `animation_edits`
- `timeline_edits`
- `mesh_edits`
- `constraint_edits`
- `parameter_model`
- `atlas_packs`

### `runtime`

Required fields:

- `skeleton`
- `atlases`

This section points at exported runtime assets rather than embedding them inline.

### `editor`

Common fields:

- `name`
- `active_animation`
- `preview_skins`
- `export_directory`
- `notes`
- `viewport`
- `timeline`
- `import_sources`

`viewport` currently includes:

- `pan_x`
- `pan_y`
- `zoom`
- `onion_skin`
- `debug_overlay`

`timeline` is optional and currently stores `fps`, a finite positive editor
display/snap rate. It defaults to `60` for existing projects. Timeline zoom and
pan are presentation state and do not alter animation duration.

`import_sources` is optional and absent from every project written before
MAR-188. It records where a project's art came from and which PSD layer became
which runtime target. Only `psd` is defined today; the object exists so a second
source format can be added without moving the ones already stored. An
`import_sources` with no `psd` is written as an ABSENT key rather than as `{}`.

```json
"import_sources": {
  "psd": {
    "path": "art/hero.psd",
    "layers_directory": "art/hero_layers",
    "layers": [
      { "group_path": ["torso"], "layer": "body",
        "slot": "body", "attachment": "body", "bone": "torso",
        "image": "body.png" }
    ]
  }
}
```

- `path` and `layers_directory` are **project-relative** and are rewritten by a
  Save As, as the sixth path family. Both are required and neither may be empty.
- `layers` is optional; absent and empty both mean "no mapping yet", which is a
  real state for a source that has been named but not yet committed.
- A layer's identity is `(group_path, layer_name)` — the exact strings Photoshop
  stored, before slot de-duplication. Two entries sharing an identity are refused
  at load, because a provenance record that cannot key itself is malformed.
- `image` is a bare file NAME resolved against `layers_directory`, never a path.
  A value containing a directory separator is refused at load. An extracted layer
  image is always a direct child of the layer directory, so a stored path could
  only ever restate the directory once per layer; keeping it a name holds the
  Save As rebase surface to two fields.

### `snap`

Optional editor-only viewport-snapping settings. Projects that omit this
section keep all four snap domains disabled while using the numeric defaults
below if Cmd on macOS or Ctrl elsewhere temporarily enables snapping during a
gesture. A MAR-165 project that has `snap` but omits the MAR-166 magnetic field
also defaults magnetic snapping to off.

```json
"snap": {
  "world_grid_enabled": false,
  "magnetic_vertex_enabled": false,
  "local_angle_enabled": false,
  "absolute_scale_enabled": false,
  "world_grid_step": 10,
  "local_angle_step_degrees": 15,
  "absolute_scale_step": 0.1
}
```

- All four enable fields are booleans. The three step fields must be finite and strictly
  greater than zero; invalid values are rejected on load and save.
- Translation quantizes the applicable absolute world target axes about world
  origin zero before parent inversion. Rotation quantizes the unnormalized
  absolute local angle. Scale quantizes signed absolute components and permits
  exact zero; uniform scale uses one deterministic nonzero driver and preserves
  its X:Y ratio and signs.
- Alt bypasses snapping even when the stored domain and Cmd/Ctrl temporary
  enablement are both active. Modifiers are transient input and never enter the
  project document, dirty state, or history.
- The visible viewport grid uses `world_grid_step` at world origin zero and may
  skip only integer multiples while zoomed out.
- FFD uses the same `world_grid_enabled` and `world_grid_step`. Magnetic matching
  is enabled by `magnetic_vertex_enabled` and uses a fixed, non-serialized,
  inclusive 8 logical-pixel Euclidean radius. The pressed selected vertex is the
  group anchor; selected active-scope members are excluded, magnetic wins over
  grid, and exact-distance ties use `(slot name, optional resolved skin name,
  displayed attachment name, vertex index)`. Candidate canvas membership is
  reevaluated under the current layout during the active gesture.
- Unknown additive members inside `snap` survive load/save. The entire section
  is omitted when it was absent and no setting has been authored.
- `snap` never enters `.mskl` or `.mbin` export and does not change runtime
  format versions, C ABI v1, or the Agent/MCP surface.

### `loop_sync`

Optional per-**lane** loop-boundary synchronization intent (MAR-172), stored as
one top-level tree that mirrors the shape of `timeline_edits.animations`. Absent
from every project that has not opted in, so every existing project serializes
byte-identically and behaves identically.

```json
"loop_sync": {
  "animations": {
    "idle": {
      "bones":  { "spine": { "rotate": true } },
      "slots":  { "body":  { "color":  true } },
      "deform": { "body":  { "body_mesh": true } }
    },
    "aim": { "bones": { "arm_l": { "rotate": true } } }
  }
}
```

- Every leaf is a boolean. `true` means the lane is opted in; `false` is accepted
  on load, means opted out, and round-trips as absence. Only opted-in lanes are
  written, and an animation, category, bone, or slot object with nothing under it
  is not emitted, so an orphan entry is unrepresentable on the write side.
- **Why a top-level tree and not a member of the lane's own value.** A lane's
  `timeline_edits` value is a bare *array*, so there is no lane object to hold a
  member; promoting it to an object would make an opted-in project fail to load
  in a build that has never heard of `loop_sync`. The top-level block degrades
  gracefully instead: an older build preserves the unknown member through
  `preserved_root`, loads the timeline normally, and plays the loop correctly —
  it simply stops maintaining it. The usual staleness hazard of a side table does
  not apply, because a lane key `(animation, bone, channel)` is invariant under
  retime, insertion, deletion, and paste, and animation rename and delete already
  move or erase the whole lane struct that owns the boolean.
- **Only three families can be opted in**: bone transform (all four channels),
  slot light-color, and mesh deform. Each carries a continuous, copyable value
  and a shared `curve`. Draw order, events, and slot attachment are piecewise
  constant, already wrap without an interpolation artifact, and an event key at
  the boundary would fire twice per loop; their lane structs gain no member, so
  the exclusion is compile-enforced rather than branch-enforced.
- **The managed key is derived, never stored.** On an opted-in lane the managed
  boundary key *is* the key at `float32(explicit duration)`, which by contract is
  that lane's last key. No per-key marker exists, so no marker can travel through
  a copy/paste into a lane where it would be a lie, and adopting an existing key
  at that time needs no code at all.
- **A derived key is never authored directly.** The GUI skips a managed boundary
  key in every value, easing, preset, and curve-mode selection and reports the
  skip, because a dopesheet box selection routinely spans one; the Agent rejects
  it atomically, because a scripted selector list does not. Removing one is
  filtered in the GUI and rejected by the Agent. The contract owns a lane's last
  key only when that key satisfies one half of the contract — it already sits at
  the boundary, or it is still the bit-exact mirror of the key at time zero that
  a previous synchronization wrote — so a last key satisfying neither is authored
  data and the boundary is created beside it rather than promoted from it.
- **The contract.** For every opted-in lane, the last key sits at
  `float32(duration)` exactly; its every value component equals the lane's first
  key's corresponding component bit for bit; its `curve` — and its `curve_y`,
  `curve_mode` and `curve_driver` — equal the first key's bit for bit; and no other key of the
  lane is within one millisecond of the boundary. Synchronization is
  one-directional: the key at time zero is authored and always wins.
- **Load validation**, each rejection carrying a JSON path such as
  `$.loop_sync.animations.idle.bones.spine.rotate`: `loop_sync` must be an
  object; it requires an `animations` object; every animation, category, bone,
  and slot value must be an object; a `bones.<bone>` key must be `rotate`,
  `translate`, `scale`, or `shear`; a `slots.<slot>` key must be `color`; a leaf
  must be a boolean; a `true` leaf requires a matching `timeline_edits` lane; and
  that lane's first keyframe must be at time zero. The explicit-duration
  prerequisite is deliberately **not** checked at load — the parser runs before
  any animation catalog exists and `animation_edits` in the same document can
  author the very duration in question — and a stale boundary key is legal data
  that load never rewrites; the first transaction reconciles it, or rejects and
  names both remedies.
- **Save validation** re-checks the two structural rules a skeleton-free
  validator can see: an opted-in lane must hold at least one keyframe, and its
  first keyframe must be at time zero.
- Unknown members *inside* the `loop_sync` tree are dropped on save, exactly as
  they already are inside `timeline_edits`, which this tree mirrors. A future
  story needing richer per-lane data should promote a leaf from `true` to an
  object and add a preserved source at that point.
- `loop_sync` never enters `.mskl` or `.mbin` export and does not change runtime
  format versions, C ABI v1, or `editor-settings.json` v1. The **managed boundary
  key does** reach the export, as an ordinary keyframe of the family the lane
  already writes, which is the entire point.

### `animation_edits`

Optional ordered animation-catalog operations applied to the referenced base skeleton before
`timeline_edits` are merged. Projects that omit this array keep the base animation catalog unchanged.

```json
"animation_edits": [
  { "op": "create", "name": "idle_copy", "animation": {} },
  { "op": "rename", "from": "idle", "to": "idle_main" },
  { "op": "set_duration", "name": "idle_main", "duration": 1.5 },
  { "op": "delete", "name": "walk" }
]
```

- `create` stores a complete animation JSON object. Duplicate therefore deep-copies timeline families unknown to the current editor and remains independent of later source edits.
- `rename` atomically remaps the animation catalog, mixing entries, editor timeline overlays, and compatible preview/queue references.
- `set_duration` authors the target animation's explicit runtime `duration` in seconds. `name` resolves
  against the catalog produced by all preceding operations. The value must be finite, non-negative,
  representable by runtime animation-time storage, and no shorter than the target's last authored key.
  The editor stores the normalized applied value and never substitutes `max(requested, inferred)` for
  an invalid manual request. A managed loop boundary key does not constrain the duration it follows
  (see `loop_sync`), so an opted-in clip stays shortenable down to its last real authored key.
- `delete` removes the animation plus its mixing entries and editor timeline overlays.
- Operations are applied in array order. Empty names, missing sources, duplicate destinations, and deleting the last remaining animation are rejected.
- Creating or moving a key past an existing explicit boundary extends that boundary in the same
  transaction. Removing a key or moving it left never shrinks an explicit duration automatically.
- Projects that omit `set_duration` retain the base asset's authored presence or inferred last-key
  fallback. Unknown future animation-edit operation objects are retained losslessly and ignored by
  this version's materializer so load/save does not erase additive data it does not understand.
- The exported `.mskl`/`.mbin` contains the resulting animation catalog; `animation_edits` remains editor-only and does not change runtime format versions.

### `timeline_edits`

Editor-side overrides that have not yet been exported into runtime assets:

- bone transform edits
- bone inherit edits
- mesh deform edits
- draw-order edits
- event edits
- slot light-color edits
- slot attachment edits

The exported runtime path merges these edits back into the `.mskl` animation layout.

#### `curve_mode` and `curve_driver` (MAR-171, project-local)

A **bone transform** keyframe object and a **slot light-color** keyframe object
may each carry two optional string members beside the `curve` field they
qualify:

| Member | Values | Absent means |
| --- | --- | --- |
| `curve_mode` | `"manual"` \| `"auto"` | `"manual"` |
| `curve_driver` | `"angle"` \| `"x"` \| `"y"` \| `"r"` \| `"g"` \| `"b"` \| `"a"` | the family's lowest-indexed component |

`curve_mode` records *why* the stored `curve` holds the numbers it holds.
`"manual"` is the pre-MAR-171 behaviour: the stored easing is exactly what the
animator put there. `"auto"` records that the stored easing is a derived value
the editor recomputes from the driver's neighbouring keys whenever they move.
The stored `curve` remains authoritative for every reader — both file formats,
the runtime, and any older editor build — so a build that has never heard of
these members reads the file correctly.

`curve_driver` names which scalar series drives the computation, and must be one
the keyframe's own family owns:

| Family | Authorable drivers |
| --- | --- |
| `rotate` | `angle` |
| `translate`, `scale`, `shear` | `x`, `y` |
| slot color | `r`, `g`, `b`, `a` |

The derived easing is for every number of the key, so making a key automatic
removes its `curve_y`.

Mesh deform, draw-order, event, and slot-attachment keyframes carry **no** curve
mode at all. A deform key's value is a vertex-offset vector with no canonical
scalar to drive a tangent, and the discrete families carry no easing.

Validation is strict rather than lenient. A non-string or unknown `curve_mode`,
a non-string or unknown `curve_driver`, a driver the family does not own, and a
`curve_driver` present while `curve_mode` is absent or `"manual"` are each a
load error with the keyframe's own JSON path. Accepting and silently dropping a
driver would lose authored data on the next save; accepting and silently keeping
one would create an in-memory state that never round-trips.

The serializer writes the pair **only** when `curve_mode` is `"auto"`, so a
project with no automatic key serializes byte-identically to a pre-MAR-171
build. Neither member ever enters `.mskl` or `.mbin`: the runtime sees only the
resolved `curve`, `.mskl` stays version 1, and `.mbin` stays version 2. Loading
never resolves, so a hand-edited document may legally hold `"curve_mode":
"auto"` beside a `curve` the editor would not produce; the stored numbers win,
and `timeline.set_curve_mode` is the explicit way to reconcile them.

Keyframe objects have never preserved unknown members — the parser builds a
fresh record and the serializer builds a fresh object — so this is the one
`.marrow.snap` discipline MAR-171 cannot reproduce. That is pre-existing
behaviour, unchanged here, and recorded as a known limitation.

#### `inherit` (MAR-184, stepped)

A bone object under `timeline_edits.animations.<animation>.bones.<bone>` may
carry an `inherit` array beside `rotate`/`translate`/`scale`/`shear` — the same
nesting the runtime uses, so the overlay is a direct member assignment at
materialization time:

```json
"timeline_edits": {
  "animations": {
    "toggle_inherit": {
      "bones": {
        "child": {
          "inherit": [
            { "time": 0.0,  "inherit": "normal" },
            { "time": 0.25, "inherit": "noRotationOrReflection" },
            { "time": 0.5,  "inherit": "onlyTranslation" }
          ]
        }
      }
    }
  }
}
```

Each keyframe carries exactly `time` (a number, seconds) and `inherit` (one of
the five runtime tokens: `normal`, `onlyTranslation`, `noRotationOrReflection`,
`noScale`, `noScaleOrReflection`). Inherit keys are **stepped**: the runtime
samples them piecewise-constant, and no easing is stored or read. Key identity
is the time, compared at `1e-6`; there is no same-time ordinal, because times
are strictly increasing by construction.

Validation, with the offending keyframe's own JSON path on every row:

| Condition | Message | Runtime also rejects? |
| --- | --- | --- |
| timeline value is not an array | `require_type` | yes |
| array is empty | `inherit timeline edits must contain at least one keyframe` | yes |
| keyframe is not an object | `require_type` | yes |
| `time` missing or non-number | `read_required_number` | yes |
| `time` not finite, outside the float32 range, or negative | `inherit keyframe time must be finite and non-negative` | **no** |
| `inherit` missing or non-string | `require_member` | yes |
| `inherit` not one of the five | `inherit mode must be one of normal, onlyTranslation, noRotationOrReflection, noScale, or noScaleOrReflection` | yes |
| times not strictly increasing | `inherit timeline edit keyframe times must be strictly increasing` | yes |
| keyframe carries a `curve` member | `inherit keys are stepped and must not carry curve data` | **no** |

**Two rows are stronger than the runtime, and the asymmetry is deliberate.** The
runtime's own inherit parser starts with no previous time, so it accepts a
negative *first* key; and it reads exactly `time` and `inherit`, ignoring any
other member, so a `.mskl` carrying `{"time": 0, "inherit": "normal", "curve":
"stepped"}` loads clean today and Marrow ignores the `curve`. Adding either
rejection to the runtime parser would make previously valid `.mskl` files stop
loading, which the format-version guarantee forbids. The rejection therefore
lives on the **overlay**, where it costs nothing: the editor is the only thing
that writes one, and a `.marrow` keyframe object has never preserved unknown
members — so accepting a `curve` here would mean silently dropping the animator's
easing on the next save.

An inherit edit whose keyframe array is empty is **skipped by both serializers**
rather than written. `ensure_bone_inherit_timeline_edit` legitimately creates one
for a bone with no imported track — that is what a project-only timeline is
before its first key lands — and writing `"inherit": []` would produce a
`.marrow` this parser refuses to reload and a `.mskl` the runtime refuses to
load.

The key is purely additive and no version moves: `.mskl` stays version 1,
`.mbin` stays version 2, `.marrow` still has no version field, and a build that
has never heard of `inherit` walks past it on the `continue` its transform
parser has always taken for an unrecognised channel key — exactly as today.

##### Editing rules (MAR-185)

MAR-185 makes these keys first-class timeline keys — selectable, retimeable,
scalable, copy/pasteable, removable, and reachable from the agent — without
changing one byte of the on-disk shape above. What it adds is a set of rules the
editor enforces on the way in:

- **No easing, ever.** An inherit key carries no `curve`, no `curve_mode`, no
  `curve_driver`, and no `loop_sync`, and the exclusion is *structural* rather
  than a branch: `InheritKeyframeEdit` has no such member, so
  `read_key_interpolation` and its siblings return `nullptr` and every easing,
  curve-preset and loop-synchronization surface refuses an inherit key by name.
  A stepped lane has no outgoing tangent to ease and no scalar to drive one.
- **Two keys of one lane can never share a time.** The minimum separation the
  editor enforces is **1 ms**, the same `kNonEventKeySpacing` every non-event
  family uses. A retime *clamps* to it against unselected neighbours; a scale
  *rejects*, naming the lane (`inherit key '<bone>'`) and the separation it
  would have produced. A paste that lands within 1 µs of an existing key
  replaces that key in place rather than inserting a second one, and an Add at
  the playhead does the same — Add and Edit are one operation.
- **An inherit timeline edit must keep at least one keyframe.** Emptying it does
  **not** clear the lane. Both serializers skip an empty edit, and
  `build_runtime_document` assigns into a *copy* of the base document, so an
  emptied edit silently restores the **imported** track on the next
  materialization. `remove_inherit_timeline_keys` refuses the last removal and
  names the remedy.
- **A lane reduced to one key at time zero whose mode equals the bone's setup
  `inherit` is pruned by the runtime at load** (`prune_constant_timelines`),
  exactly as a rotate lane whose only key is a zero angle at the origin is. This
  is pre-existing, shared with every other family, and deliberately not diverged
  from. Once pruned the lane cannot be re-created from the dopesheet, because a
  dopesheet row exists only for a materialized timeline.
- **A new key's mode is sampled from the effective animation at the playhead**,
  not from the bone's setup pose, so adding a key in the middle of a stepped
  lane never changes the pose at that instant.

`.mskl` stays version 1, `.mbin` stays version 2, and `.marrow` gains no key.

### `mesh_edits`

Current editor mesh-authoring payload:

- `weights`

This stores per-skin, per-slot, per-attachment mesh weight overrides.

Since MAR-175 every vertex Marrow writes here is canonical: no non-positive
weight, no repeated bone, at most four influences, sorted by descending weight
then skeleton order, and summing to one. The schema is unchanged -- the field
names, shapes, and types are exactly what they were, and the accepted value
range is narrower than what the loader admits, so every project Marrow can write
after MAR-175 is one it could already load before it.

MAR-176 adds automatic weight generation (`mesh.generate_weights`) and it writes
through that same canonicalizer into this same `mesh_edits.weights` shape. No
field was added, removed, or retyped, and there is no migration and no version
bump: a generated vertex is a canonical vertex.

### `constraint_edits`

Current editor constraint-authoring payload:

- `ik`
- `path`
- `transform`
- `physics`
- `operations` (optional, MAR-177)

The export path translates the four family sections directly into runtime root-level constraint arrays. An edit sets its members on the base constraint of the same name; members that the editor does not know, such as `order` and `space`, stay as they are.

#### `constraint_edits.operations`

The four family sections are **upsert** vectors, and the merge that applies them has exactly two verbs: change the root-array element whose `name` matches, and append when none does. That vocabulary can say "this constraint now has these values" and "there is one more constraint"; it cannot say "this constraint is now called something else" or "this constraint is gone" — least of all for a constraint that lives in the base `.mskl`, which the project cannot reach by upsert at all.

MAR-177 adds `operations`: an **ordered** array of rename and delete records, applied over the base document **before** the four upsert merges.

```json
"constraint_edits": {
  "operations": [
    { "op": "rename", "family": "transform", "from": "cape_pull", "to": "cape_drag" },
    { "op": "delete", "family": "ik",        "name": "arm_zero_parent" }
  ],
  "ik": [ ... ]
}
```

Field rules, enforced on load:

| Field | Rule |
| --- | --- |
| `op` | required string, exactly `"rename"` or `"delete"` |
| `family` | required string, exactly one of `"ik"`, `"path"`, `"transform"`, `"physics"` |
| `from` | required non-empty string when `op` is `"rename"`; rejected on a delete |
| `to` | required non-empty string when `op` is `"rename"`, and must differ from `from`; rejected on a delete |
| `name` | required non-empty string when `op` is `"delete"`; rejected on a rename |

Carrying the *other* op's key is rejected rather than ignored, because a silently ignored key is how a writer's typo becomes a silent no-op.

**The array is ordered, and the order is load-bearing.** A chain (`rename A→B`, then `rename B→C`) names a constraint that only exists after the first record ran; a swap (`A→tmp`, `B→A`, `tmp→B`) passes through a name that is legal only in transit; a reuse (`delete A`, then `rename B→A`) is legal in one order and a duplicate target in the other. A map keyed by source cannot express any of the three.

**Identity is `(family, name)`, never an index.** A delete renumbers everything after it, and the runtime enforces name uniqueness only *within* a family, so an IK constraint and a physics constraint may both be called `arm`; a record naming the wrong family is rejected as a family mismatch, distinctly from a name that does not exist.

**Ownership.** Which representation a lifecycle change takes is determined by where the constraint lives:

| In the base `.mskl`? | In `constraint_edits.<family>`? | Rename | Delete |
| --- | --- | --- | --- |
| yes | no | append a record | append a tombstone |
| yes | yes (an upsert shadowing the base) | append a record **and** rewrite the upsert's `name` | append a tombstone **and** erase the upsert |
| no | yes (project-only) | rewrite the upsert's `name`; no record | erase the upsert; no record |
| no | no | rejected: not found | rejected: not found |

The middle row needs both halves: an upsert whose name also exists in the base is *shadowing* it, so erasing only the upsert resurrects the base constraint, and renaming only the upsert leaves the base constraint standing beside the renamed one.

**Materialization** rewrites the root family array *and* every `skins[*].<family>` reference and `animations.*.<family>` track, because skins and animations name constraints and the runtime fails the whole load on an unresolvable one — an unpruned reference makes the exported rig unopenable, not merely wrong. The records apply to the base skeleton only: an animation that the project itself creates (`animation_edits`) uses the current names, and a rename or delete rewrites it at once. A rename never moves an element and a delete never reorders the survivors, so constraints with the same `order` are still solved in the same sequence. When a delete empties a family array, at the root or inside a skin, the **key is erased** rather than left as `[]`: the runtime rejects an empty family array outright (`"<family> constraints must not be empty when provided"`).

The section is **omitted entirely when the record list is empty**, so every project written before MAR-177 serializes byte-identically. It is editor-only: it never enters `.mskl` or `.mbin`, and `.mskl` v1, `.mbin` v2, and C ABI v1 are unchanged.

### `parameter_model`

Optional editor-only authoring source for parameter modeling. Its logical empty value is:

```json
{
  "parameters": [],
  "groups": [],
  "deformers": [],
  "blend_shapes": [],
  "art_paths": [],
  "expressions": [],
  "lip_sync": {}
}
```

When every known family is empty and there are no unknown additive fields, `save_project()` omits `parameter_model` entirely so existing projects do not change serialization. Loading an absent section produces the logical empty value above.

MAR-122 promotes `parameters` and `groups` to typed project data; MAR-123~126 promote `blend_shapes`, `deformers`, `art_paths`, `expressions`, and `lip_sync`. Every known family is therefore typed in `ProjectData`. Each typed record retains its original JSON source so unknown additive fields at the section, entry, and nested-keyform levels survive load/save even when known fields are rewritten.

This section preserves high-level authoring data that may be richer than runtime export data: group UI state, deformer lattice controls, keyform capture metadata, expression panel state, and lip-sync mapping configuration. Stable ids are immutable after creation and all references remain id based.

Export maps this source into runtime root sections as follows:

| `.marrow.parameter_model` | `.mskl` / `.mbin` root section |
| --- | --- |
| `parameters` | `parameters` |
| `groups` | `parameterGroups` |
| `blend_shapes` | `parameterShapes` |
| `deformers` | `parameterDeformers` |
| `art_paths` | `artPaths` |
| `expressions` | `expressions` |
| `lip_sync` | `lipSync` |

Persistent parameter/group/shape/deformer/expression/lip-sync mutations pass through one `Project|Runtime|Preview` transaction, mark the project dirty, and rebuild exported runtime preview atomically. Dependency-invalid deletes and failed candidate builds roll back all three impacts.

Direct preview values are deliberately not fields of `parameter_model`. Parameter sliders, numeric preview input, and agent `parameter.set` are Preview-only, undoable, mergeable for one continuous drag, and non-dirty; they are never saved to `.marrow` or exported to `.mskl`/`.mbin`.

Keyform capture compares coordinates with `1e-9 * max(1, parameter range)`. A collision is replaced only after explicit GUI confirmation or agent `replace:true`. Blend-shape capture copies animation-FFD-only offsets rather than recursively evaluated parameter output; warp capture copies the current evaluated lattice and rotation capture copies the current angle.

### `atlas_packs`

Optional editor-only atlas packing definitions for source sprites and generated atlas output metadata.

Common fields:

- `atlas`
- `atlas_name`
- `padding`
- `trim`
- `bleed`
- `filter_min`
- `filter_mag`
- `wrap_x`
- `wrap_y`
- `premultiplied_alpha`
- `sprites`

Each sprite entry currently uses:

- `name`
- `image`
- `origin_x`
- `origin_y`

`origin_x`, `origin_y` is a pixel of the source image, counted from its top left corner, and
defaults to its centre. With `trim` the packer subtracts the removed left and top border
before it writes the region's `origin_x`, `origin_y`, so trimming does not move the art.

## Reference fixtures

Use these checked-in files when updating or validating the formats:

- `assets/fixtures/player_idle.mskl`
- `assets/fixtures/player_idle.mbin`
- `assets/fixtures/player_idle.matl`
- `assets/fixtures/player_idle.marrow`
- `assets/fixtures/atlas_pack_smoke/atlas_pack_project.marrow`
- Validated MAR-122~128 fixtures: `parameter_face_basic.mskl`, `parameter_face_basic.matl`, `parameter_face_basic.marrow`, `parameter_deformer_grid.mskl`, `parameter_expression_lipsync.mskl`, and `art_path_stroke.mskl`; the comprehensive binary comparison output is generated as `/tmp/marrow_parameter_face_basic.mbin`

For fixture-to-feature mapping and validation commands, see [Fixtures](fixtures.md).
