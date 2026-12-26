# Spine motion: plan

Written 2026-12-26 against `main` at `b129301`. Revised the same day for curves whose control
times lie outside their segment; "Revision" near the end lists what changed. Programs named in
brackets, such as `causes.py`, were written for the measurements and are not in the project.

## Goal

A Spine 4 rig that is converted again moves and is coloured in Marrow as it is in Spine.
Measured on the five examples in `assets/spine-examples`:

| Check | Today | After this plan |
| --- | --- | --- |
| raptor: poses right of 41, farthest bone | 0, 179.1 units | 41, under 0.5 |
| spineboy: poses right of 89, farthest bone | 0, 233.6 units | 89, under 0.5 |
| goblins 9, owl 49, tank 17 poses (the tank's 36 treads not counted) | all right | all right |
| goblins `walk` 0.3 s, pixels that differ | 2.47 % | under 0.1 % |
| owl `up` and `left`, pixels that differ | 11.00 %, 10.46 % | under 0.1 % |
| spineboy `shoot` 0.1 s | 0.32 % | under 0.1 % |
| tank `shoot` 0.3 s and 0.5 s, frame on the smoke | 79.29 %, 70.22 % | under 0.5 % |
| `marrow_benchmark` frame time; a frame of spineboy and raptor | 1.42 ms; 8.39 and 8.27 µs | within 3 % |

A pose is right when every bone is within 0.5 units and 0.02 in its axes of the pose
computed from the Spine file by Spine's rules. For a curve that rule is: the value at the first
parameter where the curve's time reaches the wanted time. "Pixels that differ" is the share of drawn
pixels that are more than 40 of 255 away from a drawing made from the Spine files.

Existing `.mskl`, `.mbin` and `.marrow` files load and look as before. A Spine rig converted
before this plan keeps moving as it does today until it is converted again.

## Not in this plan

| What | Why not, and what is known |
| --- | --- |
| Path constraints by Spine's rule: the tank's treads | A second solver: weighted and closed paths, bones that are not a chain, four spacing modes, three rotate modes, Spine's chord rule. Larger than the four milestones here together, used by one animation of one example, and there was no second reference to check it. Without it the treads are up to 277 units from Spine's place in the setup pose and up to 1,352 in `drive`. The next plan can start from "The rule of a path constraint" near the end. One part of it can be checked against Spine itself: the rule "a curve's length is the sum of 4 chords" reproduces all 22 `lengths` that the Spine editor stored in the tank's path to 0.017 units, where a fine measurement differs by 7.08. Marrow must use Spine's chords: an exact arc length puts a tread 5.5 to 6.9 units off |
| Physics constraints and their keys, `sequence` keys, separate-axis tracks (`translatex` …), bone `inherit` keys, `rgb` and `alpha` both on one slot | None of the five examples has one; no reference. They stay skipped with today's diagnostics |
| A weighted clipping polygon that follows its bones, and deform keys of a clipping attachment | Found here, not listed before. The tank's `clipping` polygon is weighted and has deform keys in `shoot`; the importer flattens it to the setup pose. Seen for 0.2 s of `shoot`: 0.68 % of the pixels at 0.2 s. Needs skinning of clip polygons in the runtime |
| A deform offset for every (vertex, bone) pair; deform tracks that belong to one skin | Marrow keeps one offset a vertex and a track for a slot and attachment name. The importer's conversion is within 0.44 units and 0.00 % of the pixels on the examples (decision 11) |
| Different mixes for x and y of a transform constraint; `local` and `relative` transform constraints; a world-space constraint on a `noScale` bone | No example has one. The first keeps today's warning, the second today's refusal, the third is skipped with a new warning |
| A curve for each component of a colour key or an IK key | Colour: one shared curve is at most 0.6 of 255 off on the examples. IK: no key of the examples changes mix and softness at once |
| Showing or editing constraint tracks, dark-colour tracks and the y curve in the editor; listing them in `timeline.keys` | Not needed for the result. They are kept through every edit, export and `.mbin` (see the work) |
| The curve as the Spine runtimes evaluate it | They cut every curve into 10 straight pieces. That is up to 9 degrees or 7.5 units from the curve the animator drew, and more than 0.5 units off in 46 % of all frames of raptor and spineboy at 60 frames a second. Marrow follows the drawn curve, as the reference does |
| Control times outside their segment in colour, deform and constraint keys | None of their 25 bezier keys in the examples has one. They stay moved into the segment with `bezier_control_points_clamped`. Bone tracks are in milestone 3 (decision 15) |
| `Bone.updateAppliedTransform` of Spine 4.2 for sheared or mirrored bones (L-I16) | Stays a deliberate difference |

## What the code does today

Checked at `b129301`.

- **Constraint keys are dropped.** `parse_animations` in `src/runtime/spine_import.cpp` reports
  the `ik`, `transform`, `path` and `physics` sections of an animation with
  `constraint_timelines_skipped` and writes nothing. The runtime has no such track:
  `AnimationData` (`include/marrow/runtime/skeleton.hpp`) holds bone rotate, translate, scale,
  shear, inherit, slot attachment, slot colour, mesh deform, draw order and events.
  `Skeleton::update_world_transforms` (`src/runtime/skeleton_constraints.cpp`) reads mix,
  softness and the flags straight from the shared `SkeletonData`, so an instance cannot hold
  another value.
- **Transform constraint.** The same function mixes the source bone's world position and its
  local rotation, scale and shear, and adds the offset in world axes. Spine compares world
  values and turns the offset with the target.
- **Order.** The same function runs four loops: path, transform, IK, physics. The importer
  sorts each kind by Spine's `order` (`make_constraint_list`) and loses the order across kinds.
- **Curves.** A key has one `Interpolation` (`include/marrow/runtime/animation.hpp`), shared by
  x and y. `build_curve_value` in the importer merges two different curves into one
  (`multi_component_curve_approximated`) and writes `linear` when the two values are equal,
  because the stored curve is a share of the value range. `Interpolation::transform_scalar`
  (`src/runtime/animation.cpp`) reads a 64-entry table of the curve parameter at equal steps of
  time and interpolates between entries. A control time that lies outside its segment is moved
  into it by `build_curve_value` (`bezier_control_points_clamped` when it moves by more than
  `kCurveTimeRounding`, 0.001 s). The format refuses a control time outside its segment
  (`parse_interpolation`) and key times that do not rise strictly.
- **Angles.** IK uses `detail::fast_sinf`, `fast_cosf`, `fast_atan2f`, `fast_acosf`
  (`skeleton_constraints.cpp`, 34 calls); `skeleton_world.cpp` uses the exact functions.
- **Colours.** The importer keeps the Spine 3 `color` track only; `rgba`, `rgba2`, `rgb`,
  `alpha` are counted and skipped (`count_other_timelines`, `report_skipped_timelines`). The
  renderer already draws a dark colour (`RenderCommandVertex::dark_color`, the `two_color`
  shader, `SlotState::dark_color`); only a track is missing.
- **Deform.** The runtime has a deform track (`MeshDeformTimeline`: a slot, an attachment name,
  one offset a vertex). The importer skips Spine 4's `attachments.<skin>.<slot>.<attachment>.deform`.
  For a weighted mesh the renderer adds the one offset in the space of every bone that carries
  the vertex (`src/renderer/module.cpp`, where `bone_local_positions` is filled).
- **Editor.** `build_runtime_document` (`src/editor/project_runtime.cpp`) copies the base
  document and assigns lanes into it, so animation members it does not know survive.
  `merge_named_object_array_member` replaces a base constraint by the editor's own object, so
  a member the editor does not know is lost once that constraint is edited.
  `apply_constraint_lifecycle_operations` (`src/editor/project_overlay.cpp`) renames and
  deletes in the root arrays and in `skins[*]`, not in animations.
- **`.mbin`.** New JSON members travel in the generic document. `build_packed_animation_payloads`
  (`src/runtime/binary.cpp`) packs rotate and translate tracks from `AnimationData`; a translate
  track that cannot be packed fails the write. Key times are packed in 65,535 steps of the
  animation's length, and two keys in one step cannot be packed.
- **C ABI.** `include/marrow/marrow_c.h` has no constraint, key or track in it. This plan does
  not touch it.
- The `.mskl` parser ignores animation members it does not know and refuses unknown bone and
  slot names (`parse_animations` in `src/runtime/skeleton_parse.cpp`).
- **The importer's test is not in CTest.** `marrow_spine_import_smoke` is built, and passes in
  1.4 s when run by hand from the project root, but `CMakeLists.txt` has no `add_test` for it.

## What was measured

`sp2.py` is a pose of a Spine file by Spine's rules, written without Marrow,
with switches that make it wrong the way Marrow is wrong, one cause at a time. Its curve rule
is `first` in `curve_cut.py`; on the 205 poses it agrees with the
second reference, that of the review, to 0.000002 units.

**1. Eight causes of a wrong bone, and no ninth.** The reference with all eight switched on
equals Marrow `b129301` in 41 of 41 raptor poses and 89 of 89 spineboy poses, and in all
1,275 frames of the five examples at 30 frames a second (`causes.py`, `unknown.py`). The eighth,
control times moved into their segment, was found in the review: the first version of this plan
had the same move in its reference, so the check could not see it.

**2. What each cause is worth alone** (poses right, farthest bone; `causes.py`):

| Cause | raptor of 41 | spineboy of 89 |
| --- | --- | --- |
| constraint keys dropped | 2, 179.0 | 44, 233.5 |
| transform constraint by Marrow's rule | 41, 0.0 | 12, 188.3 |
| kinds in a fixed order | 41, 0.0 | 73, 111.4 |
| one curve for x and y | 23, 98.7 | 44, 35.4 |
| a curve between equal values is a line | 41, 0.0 | 86, 5.8 |
| control times moved into their segment | 41, 0.0 | 88, 0.0 (0.142 in the axes) |
| approximate angles in IK | 0, 1.7 | 30, 1.1 |
| curve table of 64 steps | 41, 0.3 | 89, 0.1 |

**3. In the order of this plan** (`milestones.py`):

| After | raptor of 41 | spineboy of 89 |
| --- | --- | --- |
| today | 0, 179.1 | 0, 233.6 |
| milestone 1: constraint keys, exact angles | 23, 98.7 | 11, 77.8 |
| milestone 2: Spine's transform rule, order | 23, 98.7 | 43, 35.4 |
| milestone 3: curves | 41, 0.0 | 89, 0.0 |

**4. Curves** (`curve_error.py`, `curve_pose.py`, `curve_bench.cpp`; 3,177 component curves).
470 keys have different curves for x and y (translate 385, scale 81, shear 4). 6 keys have a
bent curve between equal values (largest 1.45 degrees, 0.57 units). Largest error of a way to
evaluate, against the exact curve, in degrees of a rotate key and units of a translate key:

| Way | degrees | units | ns a call |
| --- | --- | --- | --- |
| table of 64 (today) | 9.22 | 11.83 | 1.9 |
| table of 1024 | 2.40 | 2.80 | |
| table, then plain Newton steps | 15.6 | 18.7 | |
| table, then up to 8 Newton steps kept inside the table's bracket | 0.004 | 0.002 | 7.6 |
| no table, up to 16 kept steps | 0.002 | 0.003 | 12.6 |
| 64 straight pieces | 0.38 | 0.33 | 6.8 |
| 10 straight pieces (the Spine runtimes) | 9.07 | 7.55 | |

The table alone is within 0.0001 of the range for 1,991 of the 3,177 curves; for those the
largest error is 0.019 degrees or units. The large errors all sit at curves that start or end
straight up. At every frame of 60 a second the table of 64 is wrong in 1 of 904 spineboy
frames (3.1 units) and in no raptor frame.

**5. Speed** (optimized build; `bench.sh`, `anim_bench.cpp`):

| Build | `marrow_benchmark` animation / constraint µs, frame ms | spineboy frame | raptor frame |
| --- | --- | --- | --- |
| `b129301` | 1.05 / 9.85, 1.42 | 8,386 ns | 8,268 ns |
| exact angles | 1.04 / 9.92, 1.42 | | |
| exact angles, every curve refined | 1.45 / 9.9, 1.43 | +2.6 % | +6.6 % |
| exact angles, no table | 1.50 / 10.0, 1.48 | +6 % | +13 % |
| exact angles, curve refined where the table is not enough | 1.06 / 10.2, 1.48 | +1.4 % | +2.0 % |

The last row is the design. With it Marrow equals the reference that has the exact curve and
keeps the causes this prototype does not touch (keys, transform rule, order, one curve for x
and y, equal values, moved control times) in 385 of 385 raptor frames and 916 of 916 spineboy
frames at 60 a second, farthest bone 0.03 (`check_variant.py`). The machine was shared; frame times vary by about 2 %.

**6. Pixels** (`pixels.py` with `spine_ref2.py`, a drawing from the Spine files with dark colours,
clipping and deform of linked meshes). Share of drawn pixels that differ:

| Picture | deform keys are worth | colour keys | of which dark keys | Marrow today |
| --- | --- | --- | --- | --- |
| goblins `walk` 0.3, skin goblin | 2.48 | 0 | 0 | 2.47 |
| goblins `walk` 0.75, skin goblingirl | 2.00 | 0 | 0 | 1.99 |
| owl `up` 0.0 / `left` 0.0 | 11.01 / 10.47 | 0 | 0 | 11.00 / 10.46 |
| spineboy `shoot` 0.1 | 0 | 0.31 | 0 | 0.32 |
| spineboy `hoverboard` 0.3 | 3.49 | 0 | 0 | 34.53 (bones) |
| tank `shoot` 0.2 / 0.3 / 0.5, frame on the smoke | 9.10 / 0 / 0 | 67.99 / 79.27 / 70.21 | 59.82 / 79.26 / 69.96 | 68.04 / 79.29 / 70.22 |

The tank's smoke is drawn black and white for a dark colour; without dark keys it is a black
shape. With deform keys and colour keys written by hand into the tracks Marrow already has
(`hand_close.py`), Marrow draws goblins, owl and spineboy `shoot` at 0.00 %, and the tank at
43.02 and 40.66 %, which is the dark keys. Marrow's drawing of a dark colour itself is right:
with a dark colour written into the setup pose on both sides, 0.00 % at 0.3 and 0.6 s.

**7. Deform of weighted meshes** (`deform_vertex.py`). Spine keeps an offset for every
(vertex, bone) pair. One offset a vertex, chosen to be exact in the setup pose, is at most
0.317 units (owl) and 0.441 units (spineboy) from Spine's vertex over all frames.

**8. Parts of IK that no example had exercised.** Softness and stretch occur only in keys.
Written into the setup data of a converted raptor and spineboy, softness moves a bone by up to
19.1 and 25.2 units and Marrow equals the rule in 41 of 41 and 89 of 89 poses
(`softness_check.py`); stretch likewise 41 of 41 (`stretch_check.py`). In the examples
themselves stretch never acts: 0 of 217 solves at 30 frames a second.

**9. Three gaps of the reference, closed in the copies here.** A transform constraint
whose mixes are all 0 must do nothing (the first reference still recomputed the bone's local values);
IK had no stretch and compress; a linked mesh did not take the deform keys of its parent
(goblingirl's feet, 2.00 % of the pixels). None changes a number of the brief's table.

**10. Control times outside their segment** (`curve_cut.py`, `cut_check.py`). Eleven bone keys
of the examples have one: seven by 0.0013 s to 0.2163 s (raptor 3, spineboy 4), four by 0.0003 s,
which is the rounding of the Spine file (key times have four decimals, curve times three). In
three of the seven the curve's time turns back and the value jumps: spineboy `death`
rear-upper-arm from 131.68 to 143.42 degrees, spineboy `jump` front-foot-tip from -24.24 to
-1.66 degrees, raptor `roar` front-arm scale by less than 0.004. At every frame of 60 a second, against
Spine's rule:

| | raptor, 379 frames | spineboy, 904 frames |
| --- | --- | --- |
| moved into the segment (today) | 6 wrong, farthest 7.98 units | 9 wrong, farthest 40.35 units |
| the rule of decision 15, evaluated exactly | 0 wrong, farthest 0.002 in the axes | 1 wrong, 1.01 units |

The one frame is `death` at 0.4667 s. The hip's curve there is one of the four that are outside
by rounding and stay moved. The frame lies 0.00003 s before the key, where the curve falls 5
units in that time: Spine's rule gives -108.3, the moved curve -109.3, Spine's ten pieces
-113.1, the key itself -113.9. Cutting those four curves too gives 0 wrong frames of 1,283 and
writes four jumps that nobody drew. On the 205 poses the rule equals Spine's to 0.00001.
The rule changes 13 keys of the five examples (7 for a control time, 6 for equal values, all in
raptor and spineboy) and adds 17 keys, 3 of them stepped.

## Decisions

| # | Decision | Reason |
| --- | --- | --- |
| 1 | Four milestones in this order: constraint keys with exact angles; Spine's transform rule with order; curves; colours and deform. Each can be merged alone | Largest error first (table 3). Exact angles go first because without them no raptor pose becomes right |
| 2 | Constraint keys are new tracks `animations.<name>.ik.<constraint>` and `.transform.<constraint>`; an instance holds its own copy of the keyed values | The values must differ per instance and per frame; nothing smaller holds them |
| 3 | A key of such a track has one curve | Enough for every key of the examples |
| 4 | The four approximate angle functions are deleted, not kept beside exact ones | +1.5 % of constraint time, within noise of the frame; 1.7 units of error gone |
| 5 | A transform constraint says `"space": "world"` to mean Spine's rule. Without it, it means Marrow's rule of today | A hand-made rig and every existing file keep their motion |
| 6 | Every path, transform and IK constraint may have an integer `order`, default 0. They are solved sorted by `order`, then by kind (path, transform, IK), then by place in their array. Physics stays last | With no `order` anywhere this is exactly today's order, so one rule serves both |
| 7 | A vector key may have a second curve, `curve_y`, for y. Colour keys keep one curve | 470 keys, up to 98 units. Baking extra keys instead would change the animator's keys and still approximate |
| 8 | A bent curve between equal values is cut in two by the importer with one added key | Exact, importer only, 6 keys. The stored form (a share of the range) stays |
| 9 | The curve table stays; a table that is more than 0.0001 of the range off at the middle of any step is refined at run time by up to 8 Newton steps kept inside the table's bracket | Exact where it matters for +1.4 to +2.0 % of a frame, against +2.6 to +6.6 % for refining every curve and +6 to +13 % without a table |
| 10 | Colour and deform keys go into the tracks Marrow has; the only new track is the dark colour, `animations.<name>.slots.<slot>.dark` | Measured by hand: 0.00 % on goblins, owl, spineboy. The renderer needs no change |
| 11 | A weighted mesh's deform key becomes one offset a vertex, exact in the setup pose | Within 0.44 units; a per-bone offset would change the format, the runtime and the renderer |
| 12 | The editor keeps what it does not show: a constraint edit merges into the base object, a rename or delete of a constraint also renames or deletes its tracks, an edited lane keeps `curve_y` | Nothing may be lost by opening and saving a project |
| 13 | The repository gets the four small rigs with their expected numbers and the 205 expected poses of the examples. The importer's smoke test checks them and is registered in CTest as `marrow.spine_import` | The acceptance must run from CTest without scratch tools; today that test runs only by hand |
| 14 | Marrow follows the drawn curve, not the Spine runtimes' 10 pieces | See "Not in this plan" |
| 15 | A bone key whose curve has a control time more than 0.001 s outside its segment is written as Spine shows it: the importer cuts the curve into pieces the format can hold and writes a jump as a stepped key of 0.00001 s. A control time at most 0.001 s outside stays moved into the segment | Moving is wrong in 15 of 1,283 frames, by up to 40 units; cutting is exact except inside the stepped keys. The format (control times inside the segment, key times rising) and the runtime stay as they are. The 0.001 s is today's `kCurveTimeRounding`: cutting curves that are outside only by the file's rounding would write jumps nobody drew, to gain one frame of 1.0 units (measurement 10) |

## The work

Files outside the job's list that this plan takes, none owned by another job:
`src/editor/project_runtime.cpp`, `project_overlay.cpp`, `project.cpp`, `project_parse.cpp`,
`project_serialize.cpp`, `timeline_controller.cpp`, `authoring.cpp`,
`include/marrow/editor/project.hpp`, `assets/fixtures/spine_rules/`,
`assets/spine-examples/expected_poses.json`. No file under `src/editor/agent_*`, `src/cli/`,
`tools/mcp/` or `src/editor/psd_*` changes.

### Milestone 1: constraint keys and exact angles

Runtime.

- `include/marrow/runtime/animation.hpp`, `src/runtime/animation.cpp`: `IkConstraintKeyframe`
  (time, mix, softness, bend_positive, compress, stretch, interpolation) in an
  `IkConstraintTimeline` with a constraint index; `TransformConstraintKeyframe` (time, the four
  mixes, interpolation) in a `TransformConstraintTimeline`. Sampling: before the first key the
  first key; numbers go from a key to the next by the key's curve; the three flags are those of
  the key at or before the time.
- `AnimationData` (`skeleton.hpp`, `skeleton_animation.cpp`): the two track lists.
  `inferred_duration` counts their last keys. `prune_constant_timelines` leaves them alone.
- `Skeleton`: a state for every IK constraint (mix, softness, bend_positive, compress, stretch)
  and every transform constraint (four mixes), filled from the data in the constructor and in
  `reset_to_setup_pose_state`, readable through two const accessors.
  `Skeleton::apply_animation` writes the sampled values after the bone tracks.
- `Skeleton::update_world_transforms`: every read of those values from `data_` becomes a read
  of the state, in the loops and in `count_unchanged_constraint_skips`. The cached state of a
  constraint (`ConstraintInputRevisionState`) also remembers the values it was solved with, and
  `constraint_inputs_match` compares them, so a changed mix solves again and an unchanged one
  is still skipped.
- `src/runtime/animation_state.cpp`: the new tracks are properties in
  `for_each_timeline_property`. Their numbers mix as the components of a slot colour do in
  `apply_current_timeline_values` and `apply_mixing_from`; their flags switch as an attachment
  key does in `apply_discrete_timelines`.
- `parse_animations` in `skeleton_parse.cpp` receives the constraint lists. A key has `time`
  and any of `mix`, `softness`, `bendPositive`, `compress`, `stretch` (IK) or `rotateMix`,
  `translateMix`, `scaleMix`, `shearMix` (transform), and `curve`. A member that is left out
  means the constraint's own value. An unknown constraint name is an error, as an unknown slot is.
- Delete `fast_sinf`, `fast_cosf`, `fast_atan2f`, `fast_acosf` and their helpers
  `fast_atanf` and `wrap_radiansf` from `skeleton_constraints.cpp` and `skeleton_internal.hpp`;
  the 34 calls use `std::sin`, `std::cos`, `std::atan2`, `std::acos` (the last on a value
  clamped to -1..1).

Importer, `parse_animations` in `spine_import.cpp`.

- The `ik` and `transform` sections are written as tracks. Spine's defaults for a key apply
  before writing: IK mix 1, softness 0, `bendPositive` true, compress and stretch false;
  transform `mixRotate` 1, `mixX` 1, `mixScaleX` 1, `mixShearY` 1. `mixY` and `mixScaleY`
  that differ from x keep today's warning.
- Spine applies a track from its first key on. When the first key is later than 0, write a
  stepped key at 0 with the constraint's setup values, as `prepend_setup_key` does for bones.
- The curve comes from `build_curve_value` over the numbers of the key.
- A track of a constraint that the importer dropped is dropped with it. `path` and `physics`
  sections keep `constraint_timelines_skipped`.

Editor and files.

- `apply_constraint_lifecycle_operations`: a rename also renames the key
  `animations.*.<family>.<name>`; a delete erases it, and the family object when it is empty.
- `inferred_duration_excluding_loop_boundaries` in `authoring.cpp` counts the new tracks where
  it walks the track lists itself.
- `compare_animation_roundtrip` (used by `marrow_inspect --compare`) samples the new tracks.
  The `.mbin` writer needs no change.
- A skin that owns a constraint: the track is applied to the state whether or not the skin is
  active; an inactive constraint is not solved, as today.

Expected after this milestone: raptor 23 of 41, spineboy 11 of 89; the IK rig 12 of 12.

### Milestone 2: Spine's transform constraint, and order across kinds

Runtime.

- `TransformConstraintData` gets `space` (local, the default, or world), read from the member
  `"space"`. `IkConstraintData`, `TransformConstraintData` and `PathConstraintData` get `order`.
- `SkeletonData` builds the solve order once (decision 6). In `update_world_transforms` the
  bodies of the path, transform and IK loops become three local functions, and one loop over
  the solve order calls them. Physics follows as today. With no `order` in a file the sequence
  of calls is the one of today: the benchmark's `checksum` must not change in this milestone.
- The world rule, for each constrained bone, with the target's world axes `ta tb tc td`:
  1. Nothing when all four mixes are 0.
  2. Rotation: the angle of the target's x axis minus the angle of the bone's x axis plus the
     offset rotation, taken the shorter way, times `rotateMix`; turn the bone's world axes by it.
  3. Position: the offset x, y turned and scaled by the target's axes plus the target's
     origin; the bone's origin goes towards it by `translateMix`.
  4. Scale: the length of the bone's x axis goes towards the length of the target's x axis
     plus the offset scaleX by `scaleMix`; the same for y.
  5. Shear: the angle between the bone's axes goes towards the angle between the target's
     axes plus the offset shearY by `shearMix`, turning the bone's y axis only.
  6. The offsets of rotation and shear change sign when the target's axes are mirrored.
- The solver works on local poses, so the new world transform is turned back into a local
  pose at once, by a new helper beside `to_parent_localf`. The origin goes through the inverse
  of the parent's world transform, as today. The axes `ra rb rc rd` are the bone's world axes
  through the inverse of the parent's axes; then rotation is the angle of `(ra, rc)`, scaleX
  its length, shearX 0, scaleY the length of `(rb, rd)`, and shearY the angle of `(rb, rd)`
  minus the rotation minus 90 degrees. These values give back the world axes exactly. For a
  bone that inherits `noRotationOrReflection` or `onlyTranslation`, "the parent's axes" are
  the ones the forward rule in `skeleton_world.cpp` uses for that mode.
  Spine's own step (`Bone.updateAppliedTransform`) shortens a sheared y axis; the two give
  the same pose in all 1,045 frames of owl, spineboy and tank at 30 a second
  (`local_rule_check.py`), and L-I16 stays as it is.

Importer.

- `parse_transform_constraints` writes `"space": "world"` and the offsets rotation, x, y,
  scaleX, scaleY, shearY. A constraint on a bone that inherits `noScale` or
  `noScaleOrReflection` is skipped with the warning `transform_constraint_skipped_inherit`.
- Every imported constraint gets `"order"` with Spine's value, 0 when Spine wrote none.

Editor.

- `merge_named_object_array_member`: when the base array has an object of that name, the
  edit's members are assigned into it and the other members stay.
- A constraint made in the editor has no `order`, so it counts as 0. In a hand-made rig that
  is today's behaviour. In an imported rig it is solved with Spine's first constraints, not
  after them; the editor has no control for `order` in this plan. One row in
  `known-limitations.md` says so.

Expected after this milestone, with milestone 1: raptor 23 of 41, spineboy 43 of 89; the
transform rig 6 of 6.

### Milestone 3: curves

Runtime.

- `VectorKeyframe` gets `std::optional<Interpolation> interpolation_y`.
  `parse_vector_timeline` reads the member `curve_y` with `parse_interpolation`.
  `sample_vector_timeline_impl` evaluates the curve once and uses it for both axes when there
  is no y curve (today it evaluates the same curve twice), otherwise each axis by its own.
- `CubicBezierLookupTable` gets a flag. `lookup_cubic_bezier_table` sets it when, at the
  middle of any of the 63 steps, the value from the table is more than 0.0001 from the value
  of `solve_cubic_bezier_parameter_precise`. `Interpolation::transform_scalar`, for a flagged
  table, starts from the table's parameter and its two neighbouring entries as a bracket and
  takes up to 8 Newton steps on the time polynomial; a step that leaves the bracket is replaced
  by the bracket's middle; it stops at an error under 1e-6.
- `build_packed_animation_payloads`: a translate track that cannot be packed is left out of
  the packed section and stays in the generic document, as a rotate track that cannot be packed
  does today; the write no longer fails for it. A track with a y curve on any key is not
  packed. A track with a stepped key of decision 15 usually cannot be packed, because the two
  keys fall into one step of the packed time (read in `populate_translate_channel`, not run).

Importer.

- `build_curve_value` gives a curve for x and, when y's curve differs from it by more than
  1e-6 in any number, a curve for y; the caller writes `curve` and `curve_y`. A component
  whose value does not change and whose curve is not bent takes the other's curve.
  `multi_component_curve_approximated` remains for colour and constraint keys only.
- A new step before it: when a component of a bezier key has equal values at both ends and a
  control value more than 1e-4 away from them, add one key. Its time is that component's curve
  time at the parameter, among 1/8 … 7/8, where the value is farthest from the ends. Every
  component's curve is cut at the parameter where its time is that time (de Casteljau); the
  new key takes the values there; both halves get their curves as shares of their new ranges.
- Control times outside their segment (decision 15), for the keys of bone tracks (`rotate`,
  `translate`, `scale`, `shear`). A new function beside `build_curve_value` returns the keys
  that stand for one key. It works on Spine's numbers, before values are converted, and runs
  before the step for equal values:
  1. A control time at most `kCurveTimeRounding` outside its segment is moved to the segment's
     end without a diagnostic, as today.
  2. For each component, find the ranges of the parameter that Spine shows. The curve's time is
     a cubic in the parameter and turns where its derivative is zero, at most twice. Go through
     the stretches between 0, the turns and 1 in order. Of each stretch where the time rises,
     keep the part that lies above every time reached before and not above the time of the next
     key. That gives one or two ranges. The value jumps where the first range does not start at
     parameter 0, where a second range begins, and where the last does not end at parameter 1.
  3. A jump is written as a stepped key that lasts 0.00001 s, or a millionth of its time when
     that is more (eight steps of a float time). A jump at the key's own time: the key becomes
     stepped and a new key 0.00001 s later starts the curve. Any other jump: a new stepped key
     0.00001 s before the jump holds the value reached there, and a key at the jump carries the
     value after it. When the jump is at the time of the next original key, that key is the
     one. Original keys keep their times and values. 0.00001 s is less than the 0.00003 s by which a frame of 30
     or 60 a second misses a key time that the Spine file rounded to four decimals, so no such
     frame falls into a stepped key next to an original key.
  4. Between jumps, a component's piece is the part of its curve between the two parameters
     that reach the piece's times (de Casteljau), written as shares of the piece's own time and
     value range. When a control time of a piece still lies outside the piece, the piece is cut
     at the time of the middle of that component's parameter range, at most three times in a
     row. What is outside after that is moved into the piece with
     `bezier_control_points_clamped`; no curve of the examples gets that far.
  5. Every cut is a key of the whole track: each component is cut at its own parameter for that
     time, and `curve` and `curve_y` are written as above. The step for equal values runs on
     every piece.
  6. A key with a jump gives one warning, `bezier_time_turns_back`. `bezier_control_points_clamped`
     remains for the leftover of step 4 and for colour, deform and constraint keys, which keep
     today's move.


Editor.

- `TransformKeyframeEdit` gets `std::optional<runtime::Interpolation> interpolation_y`.
  It is read and written as `curve_y` by `parse_transform_keyframes` and
  `build_transform_keyframes_value` (`.marrow`) and written by
  `build_runtime_transform_keyframes_value` (export). It is copied wherever a key is copied
  from the runtime or from another key: `ensure_transform_timeline_edit` (`project.cpp`),
  `make_transform_timeline_edit` and the copies near it (`timeline_controller.cpp`), the three
  copies in `authoring.cpp` that assign `interpolation`. `set_keyframe_interpolation` clears
  it: a curve set in the editor is for both axes. The graph shows the x curve.

Expected after this milestone, with 1 and 2: raptor 41 of 41, spineboy 89 of 89; the curves
rig 12 of 12. At every frame of 60 a second one of the 1,283 frames of raptor and spineboy
stays more than 0.5 units from Spine's rule: `death` at 0.4667 s, 1.01 units (measurement 10).

### Milestone 4: colours and deform

Runtime.

- `AnimationData::slot_dark_color_timelines`, of the type of the colour track, alpha unused.
  Member `animations.<name>.slots.<slot>.dark`, keys with `time`, `r`, `g`, `b`, `curve`; an
  error when the slot has no `dark` in its setup. Applied to `SlotState::dark_color` beside the
  colour track in `Skeleton::apply_animation`; counted by `inferred_duration`; mixed in
  `animation_state.cpp` wherever the colour track is.

Importer.

- `rgba` becomes the `color` track. `rgba2` becomes the `color` track from its light colour and
  the `dark` track from its dark colour. `rgb` alone on a slot becomes colour keys with the
  slot's setup alpha, `alpha` alone colour keys with the setup colour, `rgb2` alone like
  `rgba2` with the setup alpha. One curve a key from `build_curve_value`; the setup key at 0
  as in milestone 1.
- `attachments.<skin>.<slot>.<attachment>.deform` becomes `deform.<slot>.<attachment>`.
  `offset` and `vertices` are expanded to the full list. A plain mesh's offsets are written as
  they are. For a weighted mesh, with `L` the world axes of a bone in the setup pose and `w`
  the weights as the importer writes them, each vertex gets the one offset `d` that solves
  `(sum of w·L) d = sum of w·L·offset`. A key's curve is Spine's curve from 0 to 1. A track
  that starts later than 0 gets a stepped key of zeros at 0.
- A track of a linked mesh is written under the mesh it is linked to; Marrow's linked meshes
  take it from there.
- Marrow's track addresses a slot and an attachment name in every skin. The importer writes a
  track when no other skin has a mesh of its own under that slot and name; otherwise it skips
  the tracks of that name with `deform_track_ambiguous_across_skins`. In `parse_animations` of
  `skeleton_parse.cpp`, the attachment that gives the vertex count is the first with a mesh,
  not the first of that name (goblingirl has regions named like goblin's meshes).
- Deform keys of clipping, path and bounding-box attachments keep today's diagnostic.

Expected after this milestone: the pixel rows of the goal.

## Tests

All run from CTest. First step of milestone 1: register the importer's smoke test beside
`marrow.rig_rules` in `CMakeLists.txt`,
`add_test(NAME marrow.spine_import COMMAND marrow_spine_import_smoke)` with the project root as
working directory and the labels `runtime;integration;noninteractive`. It writes files with
fixed names into the temporary directory, as it does today.

The rigs and their expected numbers are in `assets/fixtures/spine_rules/`, the expected poses of the
examples in `assets/spine-examples/expected_poses.json`. The numbers were computed from the Spine
files by Spine's rules, never by Marrow. A second reference gives the same 205 poses and 12 curve
cases to 0.000005.

In `src/samples/spine_import_smoke.cpp`:

| Test | Milestone | Today |
| --- | --- | --- |
| `verify_rule_rig("ik")`: import `spine_rules_ik.json`, 12 poses within 0.02 units and 0.002 in the axes: mix on a curve, softness, a bend that flips, a first key later than 0, stretch, compress | 1 | 3 of 12; up to 108 units |
| `verify_rule_rig("transform")`: 6 poses: offset turned by the target, a mirrored order (IK before a transform constraint that follows the IK bone), mixes keyed from 0 to 1, a constraint with all mixes 0 | 2 | 0 of 6; up to 76 units |
| `verify_rule_rig("curves")`: 12 poses. Animation `curves`, 8 poses: a curve for each of x and y, a bent curve between equal values, a curve that starts straight up. Animation `outside`, 4 poses: bone `riser` has its second control time before its key and the curve's time still rises all the way; bone `turner` has both control times of x far outside, so that the time turns back and x jumps from 30.69 to 99.17 at 0.84026 s, and a plain curve in y. The import of the rig reports `bezier_time_turns_back` once and `bezier_control_points_clamped` never | 3 | 0 of 12; up to 46.9 units; `bezier_control_points_clamped` twice |
| `verify_rule_slots()`: `spine_rules_slots.json`: light and dark colour at 5 times, `rgb` alone, `alpha` alone, a first key at 0.5; deform offsets of a plain and a weighted mesh at 2 times (the weighted one must give 10 0 7 7 1.8 5.6 -1.4 0.8 at 1 s) | 4 | no colour or deform track is imported |
| `verify_example_poses()`: import the five examples, 205 poses against `expected_poses.json`; asserts the counts of table 3 as minimums after milestones 1 and 2 and all 205 after 3 | 1 to 3 | raptor 0 of 41, spineboy 0 of 89 |

In `src/tests/rig_rule_tests.cpp`, on hand-made `.mskl` text:

| Test | Milestone |
| --- | --- |
| A constraint track changes one instance and not another of the same data; `set_to_setup_pose` brings the setup values back; a key without `mix` means the constraint's mix; an unknown constraint name is refused | 1 |
| A rig without `order` and `space` gives the same pose as at `b129301` (the numbers of `transform_mixes_are_not_limited` stay); `order` alone changes which of an IK and a transform constraint sees the other | 2 |
| `curve_y`: x and y of a key at mid time are the two curves' values, to 1e-4; a `.mbin` written from it samples the same; a project that moves one key of that lane still exports `curve_y` on the others | 3 |
| A translate track with a stepped key 0.00001 s before the next key: the `.mbin` is written and samples the same before and after the jump | 3 |
| A `dark` track on a slot without `dark` is refused; the dark colour at mid time is the mean of the keys | 4 |
| Editing a mix of an imported constraint in a project keeps `order` and `space` in the export; renaming a constraint renames its track; deleting it removes the track and the project still loads | 1, 2 |

In `src/tests/runtime_math_tests.cpp`: the curve `[0, 0.8147, 0.4651, 1]` at 0.5 % of its time
gives 0.1408 within 0.001 (today's table gives 0.0812, which is 8.9 degrees off on spineboy's
150-degree key); a two-bone IK whose target is in reach puts the tip of its second bone on the
target within 0.001 units.

## Existing assertions that change

| Where | Change | Why the new value is right |
| --- | --- | --- |
| `runtime_math_tests.cpp`, the error bounds of `fast_atan2f`, `fast_sinf`, `fast_cosf`, `fast_acosf` | Deleted with the functions | Nothing approximates any more |
| `spine_import_smoke.cpp`, `verify_real_asset_constraint_timeline_warnings` and the `constraint_timelines_skipped` entry of `verify_unsupported_field_report` | Only the tank's `path` section is still reported | IK and transform sections are imported |
| `verify_skipped_timeline_reports` | `rgba`, `rgba2`, `rgb`, `alpha` and mesh `deform` are no longer reported; the tank's clipping deform still is | They are imported |
| `verify_curve_regression_fixture`, `verify_goblins_curve_import`, `verify_curve_times` | A key with two curves has `curve` and `curve_y` and no `multi_component_curve_approximated`; a key between equal values with a bent curve has one more key | Decisions 7 and 8 |
| `verify_curve_times`, the case "a control time far outside" (`[-0.2, 2, 1.4, 9]` from 0 to 10 in 1 s) | Was one key with the curve `{0, 0.2, 1, 0.9}` and `bezier_control_points_clamped`. Becomes, in Spine's numbers to 0.001: the key at 0 stepped; a key at 0.00001 with 0.9309 and the curve `{0.1167, 0.26147, 0.78758, 0.72486}`; a stepped key at 0.99999 with 8.4439; the key at 1; one `bezier_time_turns_back`. The cases "off by rounding" and goblins `right-upper-leg` stay | The curve's time first runs back before the key and at the end runs past the next key. Spine shows the parameters 0.1215 to 0.765 only (`curve_cut.py`) |
| Any count of the diagnostics of raptor or spineboy | `bezier_control_points_clamped` no longer appears (raptor 3 keys, spineboy 4); `bezier_time_turns_back` appears for raptor 1 key, spineboy 2 | Decision 15 |
| `verify_transform_mixes`, `verify_constraint_order` | Imported constraints carry `space: "world"` and `order` | Decisions 5 and 6 |
| Any IK number in `rig_rule_tests.cpp` or `runtime_math_tests.cpp` that was produced by the approximate functions | Replaced by the value of the law of cosines | The old number carried up to 0.005 radians of error |
| `marrow_benchmark` `checksum` 59403.79 | 59422.32 after milestone 1; unchanged by 2 and 4 | Exact angles move poses by fractions of a unit |

## Documents

- `docs/root1/format-spec.md`: the animation tracks `ik`, `transform` and `slots.<slot>.dark`;
  `curve_y`; `order` and `space` with both rules of the transform constraint in words; the
  solve order (decision 6) in place of "the kinds in a fixed order".
- `docs/agent-notes/known-limitations.md`: remove L-E22, L-E24, L-E25, L-E30, L-E31. Rewrite
  L-E20 (path and physics remain, with the tread numbers), L-E21 (what is still skipped) and
  L-E23 (x and y mixes, `local`, `relative`, `noScale`). Add rows for the weighted clipping
  polygon (0.68 %), the one deform offset a vertex (0.44 units), control times outside their
  segment (a jump is a stepped key of 0.00001 s; a control time up to 0.001 s outside is moved,
  one frame of 1.0 units in spineboy `death`; colour, deform and constraint keys are still
  moved), the one curve of colour keys (0.6 of 255), the tracks the editor does not show,
  the `order` of a constraint made in the editor, and the 10 pieces of the Spine runtimes.
  Correct the count line.
- `docs/root1/cli.md`, Drawing: a Spine rig converted before this change has to be converted
  again to move as in Spine.
- `docs/agent-notes/validation.md`: the benchmark numbers after each milestone.

## How to accept

```bash
cmake -S . -B build && cmake --build build -j 8
ctest --test-dir build --output-on-failure            # all green after every milestone
ctest --test-dir build -R 'spine_import|rig_rules|runtime_unit' --output-on-failure
cmake -S . -B build-bench -DCMAKE_BUILD_TYPE=Release && cmake --build build-bench --target marrow_benchmark
./build-bench/marrow_benchmark --frames 240 --samples 5      # frame_ms within 3 % of 1.42 on a quiet machine
```

1. The goal's table. Poses come from `verify_example_poses`; it prints, for each example, the
   poses right and the farthest bone. The numbers expected after milestones 1 and 2 are
   predictions. At every frame of 60 a second
   every bone is within 0.5 units of Spine's rule but in spineboy `death` at 0.4667 s.
2. Pixels against a drawing made from the Spine files: the goal's numbers. Tank `shoot` 0.2 s
   keeps about 0.7 to 1.5 %: the clipping polygon, not in this plan.
3. Speed on real rigs: a frame of the converted spineboy and raptor within 3 % of `b129301` on the
   same machine.
4. `./build/marrow_inspect <name>.mskl --compare <name>.mbin` passes for the five converted
   examples.
5. Open `assets/fixtures/player_idle.marrow` in the editor and play it: as before.

## Revision

The first version moved control times that lie outside their segment into it, in the importer
and in the reference alike. The review found that Spine does not: it shows the value at the first
parameter where the curve's time reaches the wanted time. What changed:

| Where | Before | Now |
| --- | --- | --- |
| The reference `sp2.py` and the expected poses of the examples | control times moved | Spine's rule. 2 of the 205 poses changed: raptor `jump` 1.0886 s (front-foot1, 0.011 units) and spineboy `death` 0.6413 s (front-fist, 0.142 in the axes). The file with 80 poses did not change |
| `spine_rules_curves.json`, `spine_rules_expected.json` | 8 curve cases | 12: the rig has two more bones and the animation `outside`. The 8 old cases and the ik, transform and slot numbers are the same to the last digit |
| Measurement 1 | seven causes | eight |
| Table 2 | | new row: control times moved, raptor 41 of 41, spineboy 88 of 89 |
| Table 3, after milestone 2 | spineboy 44 of 89 | 43 of 89 |
| Measurement 4, table of 64 at 60 frames a second | wrong in 2 of 904 spineboy frames, 3.9 units | 1 of 904, 3.1 units |
| Measurement 10, decision 15, milestone 3 (importer, `.mbin`), tests, assertions, documents | "not in this plan": at most 0.14 units | in milestone 3 |
| The goal's table, tables of speed and pixels, milestones 1, 2 and 4 | | unchanged |

## The rule of a path constraint

For the next plan. It was written out, run on the tank and checked only as said under "Not in this
plan".

1. The control points of the path are taken in world space. A weighted point is the weighted sum of
   its bones' transforms.
2. The length of one curve of the path is the sum of 4 chords at equal steps of its parameter. A
   place inside a curve is found on 10 such chords.
3. The first bone starts at `position`, which is a share of the path's length in the position mode
   `percent`. Every next bone starts one space further on; a closed path wraps around. The space
   after a bone depends on the spacing mode. `length`: the bone's length plus `spacing`, times the
   world scale along its x axis. `fixed`: `spacing` times that scale. `percent`: `spacing` times
   the path's length. `proportional`: the bone's share of all lengths, times `spacing`.
4. The bone's origin moves towards its place by `mixX` and `mixY`. The rotate mode `tangent` turns
   the bone along the curve. `chain` turns it towards the next bone's place and then counts on from
   the bone's own tip, so that the chain stays closed. `chainScale` also stretches it to reach.
5. The bone's local values follow from its new world values.

## Progress

- M1 to M4: done in a copy and reviewed, 2026-12-26. What a rig from Spine still loses is in
  `docs/agent-notes/known-limitations.md`: L-E20, L-E21, L-E23, L-E42 to L-E51 and L-I25.
- Where the code differs from this plan:
  - **M1.** A layer with a bone filter moves a constraint only when it holds all bones of the
    constraint. A constraint that stops applying marks its bones as moved. Renaming or deleting a
    constraint runs before the edits of its animation. The round trip compares constraint tracks,
    and onion skins use the times of their keys.
  - **M2.** All five inherit modes work, so there is no `transform_constraint_skipped_inherit`. All
    bones of one constraint start from the pose before it. `noRotationOrReflection` was wrong on a
    scaled skeleton and is right now.
  - **M3.** A curve is cut where its time runs slowest, so two axes need at most two such cuts; the
    rule in this plan left 80 pieces clamped in 4,670 random segments, this one none. A curve is
    also cut when a value ends within 1 % of its bend, because shares of so short a way are too
    coarse in 32 bits. Jumps closer than four stepped keys count as one. A track that the packed
    numbers of a `.mbin` cannot follow, such as one with a jump, stays in its generic document.
    `timeline.keys` lists a second curve as `interpolation_y`, setting a curve replaces both, and
    `timeline.scale_key_times` lets a jump shrink with the keys around it.
  - **M4.** A region with the name of a four-vertex mesh in another skin gets a fifth vertex
    (goblingirl's `pelvis`, up to 6.5 units). A deform track is ambiguous only when the mesh of the
    other skin has as many vertices or keys of its own. Deform keys of a linked mesh that shares the
    keys of its parent are reported.
- Found in the review and fixed: Marrow took every whole turn off the angle to a constraint's target,
  Spine takes one. A bone that had turned further went the wrong way.
- Checked twice, by the Worker and in the review, with separate tools. The expected numbers come from
  a reference that follows Spine's rules and shares no code with Marrow:

  | | `b129301` | now |
  | --- | --- | --- |
  | the 205 poses of the plan | raptor 0 of 41, spineboy 0 of 89 | all, farthest 0.04 units |
  | every frame of the five examples at 60 a second | not measured | 2,495 of 2,496 |
  | playing spineboy and raptor, a frame | 8.5 and 8.4 us | 7.9 and 7.2 us |

  - The frame that is off is spineboy's `death` at 0.4667 s, by 1.0 units (L-E50).
  - 17,440 random rigs with IK, transform constraints and curves: 4 differ. Three have an angle of
    exactly half a turn, where rounding picks the side, and in one the numbers of 32 bits alone move
    the reference as far.
  - 76 pictures of the examples against pictures drawn from Spine's rules: 75 have less than 0.01 %
    of their pixels off. The tank's `shoot` at 0.2 s has 1.5 % (L-E48).
  - Constraint and dark color keys mix like light color keys in 75,000 random runs of three tracks.
    2 of 5 million moments differ, each within a millionth of a second of a stepped key.
- A rig that was imported before has to be imported again. Rigs with IK or physics move a little even
  without that, because angles are exact now: at most 0.54 units for IK, and 6.2 for the tip of a
  ribbon while its physics runs.
- Open: the path constraint, whose rule is above, and with it the tank's treads.
