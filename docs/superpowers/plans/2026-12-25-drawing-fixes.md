# Drawing and import fixes: L-E17 to L-E19, PSD layer order (L-G1), Spine 4 import

**Goal:** art is drawn upright, rotated atlas regions show their own pixels, a part the
rig does not show in its setup pose is not drawn, a PSD is read as Photoshop stores and
shows it, and a Spine 4 file is posed as Spine poses it. Existing characters will look
different; Spine and PSD sources have to be imported again, once. Approved by the user.

Two Workers in separate copies (A: renderer, atlas loader, PSD; B: skins, Spine import,
runtime rules for constraints and bones), then one merge milestone. Each ends with build
and `ctest` green. Do not commit unless asked.

## The rules being fixed (documented nowhere today)

- World y points up. Atlas page and region image coordinates start at the top left,
  y down. A region's `x`, `y` is the top-left corner of its rectangle on the page;
  `width`, `height` is the size of the **upright** image.
- `origin_x`, `origin_y` is the pixel of the upright image, from its top-left corner,
  that sits on the slot's bone. Row `r` is drawn at local y `origin_y - r`.
- `rotate` is 0, 90, 180 or 270: the upright image was turned counter-clockwise by
  that angle before it was stored. With 90 and 270 the rectangle on the page is
  `height` x `width`. For a point `u`, `v` of the upright image (0..1, from the top left):

  | rotate | page x | page y |
  | --- | --- | --- |
  | 0 | `x + u*width` | `y + v*height` |
  | 90 | `x + v*height` | `y + (1-u)*width` |
  | 180 | `x + (1-u)*width` | `y + (1-v)*height` |
  | 270 | `x + (1-v)*height` | `y + u*width` |

- Mesh `uvs` are such `u`, `v` pairs. A vertex at the top of the art has the smaller `v`.
- A PSD stores its layers bottom first, and a group as its divider (`lsct` 3), then
  its contents, then its header (`lsct` 1 or 2, which carries the name). Slots are in
  drawing order: the bottom layer is the first slot. A hidden group hides every layer
  below it, nested groups included.
- A slot shows its setup attachment only if an **active** skin (the default skin is
  always active) holds an attachment for that slot: one of the same name, or, when the
  slot is not empty, the skin's only attachment for it, which replaces the art. A slot
  whose setup attachment is empty stays empty until an attachment key fills it. A rig
  without skins is drawn as today.
- A transform constraint moves rotation, translation, scale and shear from the bone's
  own pose towards its goal by a mix each: `pose + (goal - pose) * mix`. These four
  mixes may be any finite number: 0 has no effect, 1 reaches the goal, -1 goes the same
  distance the other way. IK, path and physics mixes stay within 0 to 1.
- Constraints of one kind are evaluated in the order of the `.mskl`; the kinds in a
  fixed order: path, transform, IK, physics.
- A bone's tip, which IK and physics use, is (`length`, 0) when the bone has a `length`
  above 0, otherwise the setup position of its farthest child, as today.
- Before the first key of a track Marrow holds that key. Spine shows the setup pose
  there, so the importer has to write it as a key.

## Decisions

| Decision | Why |
| --- | --- |
| The renderer converts; `.matl` files and `version` 1 stay valid | The packer (`atlas_packer.cpp:701-702`, trim subtracts the top) and the PSD import (`psd_import.cpp:1124-1125`) already write the origin from the top left, and only that reading is the same for a trimmed and an untrimmed region. Measuring from the bottom would keep today's rectangles but make both writers and every trimmed atlas wrong |
| `player_idle.matl` (and `exports/`): `arm_l` and `mage_arm_l` `origin_y` 72 becomes 24 | These two hand-written values were tuned against the flipped drawing. With 24 the arm keeps its rectangle (y -12..84), so position pins stay as they are |
| Spine region attachments get `uvs` `[0,1, 1,1, 1,0, 0,0]` | `build_region_quad` lists the corners bottom-left first (`spine_import.cpp:1099-1126`) and pairs them with top-left uvs (`:1670-1678`). It is stored in the `.mskl`, hence the re-import |
| The six fixture `.mskl` with a hand-written quad mesh get the same `uvs` | They carry the same wrong pairing: `player_idle`, `exports/player_idle`, `parameter_face_basic`, `parameter_deformer_grid`, `linked_mesh_deform_inheritance`, `spine_import_sample` (3 quads) |
| The atlas loader and the Spine atlas import reject a `rotate` that is not a multiple of 90; negative values count modulo 360 | Nothing can draw such a region; today it loads and is ignored |
| `.matl` takes Spine's numbers unchanged (`bounds` width and height are the upright size) | The importer stays a copy and atlases imported earlier become right without re-import. 90 is checked on the five example atlases (58 such regions); 180 and 270 follow the same rule and have no example |
| PSD: the canvas bottom-left corner is the world origin. Bone `y = P - group.top` and region `origin_y = P - layer.top`, where `P` is the parent group's top, or the canvas height at the top level | The picture comes out as in Photoshop, in positive coordinates, with the canvas bottom as the ground line. `origin_x` and nested `origin_y` keep today's values |
| The PSD importer reads the layer records from the last to the first and changes nothing else | `2layers.psd` and `group.psd` (psd-tools test files; the second names Adobe Photoshop CC 2018 as its writer) and a file written here with ImageMagick 7.1.2 all store the bottom layer first; `group.psd` has the divider before the header. Read backwards, that is the order the group stack (`psd_import.cpp:730-753`) and the slot sort (`:989`) already expect. Today a real group is refused and flat layers are stacked in reverse |
| A file whose group header comes before its layers is refused with a message that says so | No program was found that writes it (Photoshop and ImageMagick do not); only Marrow's two fixtures and its test synthesiser did. Flat layers in the inverse order cannot be told apart |
| The two fixtures and the synthesiser's output get their **whole** record list reversed, not only the group markers | Then the same tree imports to the same bones, names and slot order as before, so no order or name assertion has to change (measured below). One that does is a sign of a mistake |
| A hidden PSD group makes no slot for any layer below it and no bone for itself or a group inside it | Photoshop does not show them. The layers keep their own eye flag, which is all the importer reads today (`psd_import.cpp:433`). A bone without layers has no bounds to place it. `hidden-groups.psd` of psd-tools, written by Photoshop CS3, confirms it: only the group's header is hidden, and the flattened picture in the file lacks the layer below it |
| PSD bundles made before this change get no marker, no refusal and no warning | They never worked with a real file: the picture was upside down, the bottom layer covered the rest and any group was refused. A reimport shows its changes for review and keeps a backup. One sentence in the documents: such bundles have to be imported again as new ones |
| A skin never fills a slot that is empty, default skin or not | Goblins has `eyes` empty in setup and `eyes-closed` as the only attachment in both skins; any exception for chosen skins would draw closed eyes |
| A setup attachment that only a non-active skin holds is not drawn | Same fault: a part the rig does not show is drawn (19 slots in goblins). It is also how a part that exists only with a skin is built once a skin can no longer fill an empty slot. No test pins today's behaviour (measured) |
| An attachment **key** may still name an attachment of a non-active skin | `player_idle`'s `mesh_base` skin and `marrow.runtime_fixture_smoke` depend on it ("Mesh deform playback did not activate…" when removed). Recorded as a known difference from Spine |
| `set_skin` keeps resetting slots to the setup pose | `apply_animation` re-derives every slot on each call (`skeleton_animation.cpp:786-787`), so a key that hides a slot wins again on the next apply. Guard test only |
| The Spine importer reads `mixRotate`, `mixX`, `mixScaleX`, `mixShearY`, each 1 when absent, and still reads the 3.8 names; a 4.x name wins | The five examples (4.2.22) write only the new names, so today every mix becomes 1, and it is stored in the `.mskl`. Keeping the old names costs nothing: they are read first into the same variables |
| `mixY` and `mixScaleY` default to `mixX` and `mixScaleX`. When one differs, the x value is imported and one warning names the constraint and both values | Marrow has one translate mix and one scale mix. x is the value the file always defines; a mean would be right on neither axis. None of the five examples has the case |
| The four mixes of a transform constraint may be any finite number in the `.mskl`, in project edits, in the agent operation and in MCP; "no effect" is `== 0` | Spine does not limit them. Spineboy `shoulder` and owl `control-back` have `mixX: -1`; in Spine's own setup pose it holds the owl's `control-back`, to which the `head-base` mesh is bound, 51 units from its bone position |
| The Spine importer reads a bone's `inherit` and still reads `transform`; `inherit` wins | 4.2 renamed the member. `spine_import.cpp:1309` reads only the old name, so every such bone becomes `normal` and feet and hands turn wrongly |
| The constraints of each kind are written sorted by `order` (missing is 0, the sort is stable) | The importer never reads `order`; it keeps the file's order, which is alphabetical. An order across kinds cannot be kept (see the end) |
| Curves: an array is always times and values. Control times are clamped into the segment and never swapped. No guessing | 64 of 1,863 rotation curves are wrong today, some by a factor of 98 (raptor walk 519 units off, 57 after; spineboy death 487, then 6). 63 have a first control time after the second, which is legal and which Marrow's loader and solver accept: `control_points_fit_segment` rejects them, they are then taken for normalized numbers, and `sanitize_normalized_curve` swaps the times without the values. One ends 0.0003 after its key because the file rounds times. Normalized arrays belong to Spine before 4, and the importer refuses such a file (`parse_spine_version`) |
| A track whose first key is later than 0 gets a stepped key at 0 with the setup value; the runtime stays as it is | Spine shows the setup pose before the first key (the goblin walks with closed eyes until 0.8 s; spineboy's portal is 600 units off, 38 after) |
| A bone in `.mskl` gets an optional `length` (number, 0 or more), written by the importer | IK guesses a bone's length from its farthest child (`skeleton.cpp:27`) and the importer drops Spine's `length`: the rider's legs on the raptor are 37 degrees off in the setup pose. `.mbin` stores bones as the generic document and needs no format change |
| Every animation track the importer drops without a message gets one diagnostic, nothing more | Slot `rgba` and `rgba2`, mesh deforms under `attachments`, separate-axis bone tracks, bone `inherit` keys. Importing them is listed at the end |
| The editor's sliders for the transform mixes still run from 0 to 1, but a typed number is no longer cut to that range | A slider writes only on input and each setter writes one mix (`shell_constraints.cpp:1688-1740`); the edit copies the other three from the rig (`:434`). What has to hold is that such an edit validates and saves, which is tested through the operation |

## Measured

By the planner, in a scratch copy, without the five Spine import faults and the hidden
group:

- Every other change of this plan together, with the expectation changes listed under
  the Workers and no others: the whole suite passes.
- Setup poses of the five examples against `spine_ref.py`, pixels clearly off: owl
  0.0 %, tank 0.0 %, goblins 0.0 %, spineboy 3.4 %, raptor 10.2 %. Before, on the
  lead's frames: 27, 63, 26, 85 and 32 %.
- `2layers.psd` against its flattened picture: 0.5 %, at colour edges. A nested-group
  PSD in Photoshop's order: 0.0 %.

By the lead, over 205 poses (every animation of the five examples) against a
calculation from the Spine JSON alone, with the import faults closed by hand in the
converted files (`variants.py`) and a runtime that has `length` and free mixes: goblins
9 of 9, owl 49 of 49, tank 17 of 17 poses right; raptor and spineboy within 2 units in
the setup pose.

Scratch tools, not kept in the repository:
`verify/rig/` (each file starts with its usage: `spine_ref.py`, `compare.py`,
`posed.cpp`, `pose_check.py`, `variants.py`, `make_psd.py`, `psd_cli.cpp`, `psd_real/`),
`planner/psd/` (`records.py` prints a PSD's records, `reverse_records.py` reverses them).

## Worker A — renderer, atlas loader, PSD

Owns `src/renderer/`, `src/runtime/atlas.cpp`, `src/editor/psd_import.cpp`,
`include/marrow/marrow_c.h`, `assets/fixtures/` except `spine_import_sample.*`,
`src/samples/renderer_sample.cpp`, `runtime_fixture_smoke.cpp`, `psd_import_smoke.cpp`,
`src/tests/runtime_math_tests.cpp`, `tools/tests/test_marrow_cli.py`.

- `src/renderer/module.cpp`: `mesh_uv` (`:1810-1819`) applies the table. One new
  helper returns the four local corners and uvs of a region, bottom-left, bottom-right,
  top-right, top-left (the order and winding of today), with
  `left = -origin_x`, `right = width - origin_x`, `top = origin_y`,
  `bottom = origin_y - height` and uvs from `mesh_uv`. Both copies (`:2087-2098`,
  `:3175-3186`) call it. Everything else (C API commands, software rasterizer, editor
  picking, benchmark) consumes the command vertices and needs no change.
- `src/runtime/atlas.cpp:321-331`: the `rotate` rule, as a load error.
- `src/editor/psd_import.cpp:965-972`, `:1114-1125`: the PSD formulas.
- `src/editor/psd_import.cpp:715-717`: once `parse_layer_records` has returned (it reads
  the channel data in file order), reverse `records` and number `stack_order` anew.
  `:732-735`: a divider met with no open group is refused with
  `PSD group header appeared before its layers; Photoshop stores it after them.`
- `src/samples/psd_import_smoke.cpp:560-650` (`write_synthetic_psd`): one block of
  record bytes and one of pixel bytes per record, both lists written last to first.
  The `SynthLayer` lists keep their meaning (first entry on top); `inverse_group_order`
  is untouched and now produces the refused order. The comments at `:424-441`,
  `:548-559`, `:6073-6094` no longer say the order cannot be known.
- Both `assets/fixtures/psd_import_sample*.psd`: reverse the five records and their
  channel data blocks. The file size and every other byte stay.
- `import_psd_to_runtime_bundle` makes its output paths absolute first: a relative
  `staging_root` of `import.psd_layers` fails today, because the packer joins the path of
  an extracted layer to itself.
- `src/editor/psd_import.cpp:740-776`: a group is hidden when its header's eye is off
  or its parent is hidden. A hidden group is still tracked, so that its divider closes
  it, but makes no bone, and a layer below it is skipped like a hidden layer. For the
  tests the synthesiser gets a hidden flag for a layer and for a group.
- `include/marrow/marrow_c.h:106-115`: state the region rules in the comment. No ABI
  change.
- Fixtures: the `uvs` of the five `.mskl` that are not `spine_import_sample` and the
  `origin_y` edit, then `./build/marrow_inspect --export-binary` for both
  `player_idle.mbin` files.

**New tests, each failing today**

- `src/tests/runtime_math_tests.cpp`: a region 4 x 2 at a known place with origin
  (1, 0.5): the command's top vertices carry the region's top row and sit at
  `y = +0.5`, the bottom ones at `-1.5`. The same region with `rotate` 90, 180, 270:
  the four uvs are the page corners the table gives, and a mesh `uv` (0.25, 0.75)
  lands where the table says. A `.matl` with `rotate: 45` does not load; `-90` is 270.
- `tools/tests/test_marrow_cli.py`: the arm region painted red in its upper half and
  green in its lower half renders red above green. An atlas whose arm region is stored
  turned 90 degrees, with `"rotate": 90`, renders the same picture as the upright
  atlas (compare pixels, with nearest filtering).
- `src/samples/psd_import_smoke.cpp`, layer order: O1's accepted arm is a group in
  Photoshop's order and imports with two layers under `torso` (refused today). Of two
  overlapping top-level layers the lower is the first slot and the overlap has the
  upper one's colour (reversed today). The bytes written for `fixture_tree()` begin
  with the `lsct` 3 record `</Layer group>` and end with `shadow`, checked without the
  importer, so the writer cannot follow the parser into a wrong order again.
- `src/samples/psd_import_smoke.cpp`, hidden groups: a visible layer inside a hidden
  group makes no slot and the group no bone; with a hidden group inside a visible one
  the outer bone and the outer layers stay and nothing of the inner group is imported.
  Guard: a hidden layer in a visible group is skipped, as today.
- Guard, passes today and must keep passing: a trimmed and an untrimmed pack of the
  same sprites render the same pixels (`tools/tests/test_marrow_cli.py`).

**Existing assertions that change, and why the new value is right**

- `src/samples/renderer_sample.cpp:44-74` (`validate_attachment`): vertex 0 is the
  bottom-left corner and is compared with `expected_v_max`, vertex 2 with
  `expected_v_min`. The numbers its callers pass (`:1358-1398`) stay.
- `src/samples/renderer_sample.cpp:1848-1875`: the fixture mesh's lower vertices 0 and
  1 expect `v` 1.0, the upper 2 and 3 expect 0.625. That is the fixture `uvs` edit.
- `src/samples/runtime_fixture_smoke.cpp:5100`: `arm_l` `origin_y` 24, the fixture edit.
- `src/samples/psd_import_smoke.cpp:349-361`, `:414-416`: on the 64-high canvas a
  layer with rows `top..bottom` is drawn at `y = 64-bottom .. 64-top`: body 28..52,
  arm_l 36..44, shadow 16..24, reimported body 26..50. The x values and the origins
  asserted at `:321-324` stay.
- `src/samples/psd_import_smoke.cpp:6132-6172` (O1): the refused arm expects the new
  text, and the summary no longer says the order is unknown. No other PSD assertion
  about names, bones or order changes, here or in any other test.
- `tools/tests/test_marrow_cli.py:851-873` must pass **unchanged**; if it fails, the
  fixture origin was not corrected.

## Worker B — skins, Spine import, constraints and bones

Owns `src/runtime/skeleton_skin.cpp`, `skeleton_constraints.cpp`, `skeleton_parse.cpp`,
`skeleton.cpp`, `skeleton_animation.cpp`, `spine_import.cpp`, `shell_constraints.cpp`, `include/marrow/runtime/skeleton.hpp`,
`src/editor/project_validation.cpp`, `project_parse.cpp`, `agent_handlers_constraints.cpp`,
`tools/mcp/tools/editing.py`, `src/samples/spine_import_smoke.cpp`,
`assets/fixtures/spine_import_sample.*`, `CMakeLists.txt` and the new
`src/tests/rig_rule_tests.cpp`, a test program of its own that links `marrow_editor`
and is registered like `marrow.mesh_weight_model` (`CMakeLists.txt:699`, `:1310`).

- `apply_active_skin_attachments` (`skeleton_skin.cpp:91-124`): skip the
  only-attachment replacement when the slot's attachment name is empty.
- `apply_setup_attachments` (`:66-89`): after the active skins were applied, a slot
  whose attachment comes from a skin that is not in `active_skin_indices_` is emptied.
  A slot whose attachment resolves in no skin at all is left alone, as today.
- `find_attachment_source_in_skins` (`skeleton_parse.cpp:649-690`): look for the slot's
  own attachment (slot and name) in every skin first, the default skin leading, and only
  then for the name alone. Today each skin is tried both ways in turn, so an equal name
  in another slot of the default skin wins over the slot's own attachment in another
  skin, and the slot shows the other slot's art (7 of 32 random rigs with the two
  changes above; spineboy has 7 names in several slots, tank 14).
- `prune_constant_timelines` (`skeleton_animation.cpp:306-310`) drops a track whose only
  key, at 0, names the slot's setup attachment. With skins such a key has an effect, so
  the track is dropped only when the default skin holds that attachment and no other
  skin holds any for the slot. (Found by Worker B.)
- `apply_slot_attachment_keyframe` (`:211-262`) and `resolve_current_attachment` are
  not changed. State the rule in the comment of `set_skin` in `skeleton.hpp`.
- `spine_import.cpp:1670-1678`: the quad `uvs`, also in the three quads of
  `spine_import_sample.mskl`. `:4895-4911`: the `rotate` rule, as an import error.
- `spine_import.cpp:2988-3023`: after the 3.8 names read `mixRotate`, `mixX`,
  `mixScaleX`, `mixShearY` into the same variables, then `mixY` and `mixScaleY` with
  their defaults; a differing one adds a warning through the helper at `:117`.
- `skeleton_parse.cpp:3611-3670`, `project_validation.cpp:672-675`,
  `project_parse.cpp:3602-3640`, `agent_handlers_constraints.cpp:424-427`: the 0-to-1
  checks of the four transform mixes become finite checks. `editing.py:1009-1012`:
  plain numbers. The path, IK and physics checks beside them stay.
- `skeleton_constraints.cpp:414-417`, `:995-996`: a transform constraint is skipped
  only when all four mixes are `== 0`, without `clamp_mix`. `:984-987`: no `clamp_mixf`.
  `:1053-1078`: each `> 0.0f` becomes `!= 0.0f`, and this block must not go through
  `mix_scalarf` and `mix_rotation_degreesf` (`:647-655`), which clamp once more and are
  shared with the path block: give it unclamped twins.
- `src/editor/shell_constraints.cpp:1684`: the sliders of the four transform mixes lose
  `AlwaysClamp`, so that a number typed with Ctrl+click may lie outside 0 to 1.
  Otherwise a mix of -1 could not be typed back in after an edit.
- `spine_import.cpp:1309-1327`: read `inherit`, then `transform`, with the same values.
- The IK, transform (`:2900-3045`) and path constraint lists are each sorted by `order`
  before they are written.
- `spine_import.cpp:773-955` and the multi-component branch after it: clamp both control
  times into the segment and normalize times and values against it. Only 4.x files get
  this far, so there is no branch for normalized arrays.
  Remove the swaps (`sanitize_normalized_curve` `:834`, `:934`, and `:974` in the
  multi-component branch) and the order test in `control_points_fit_segment` (`:797`).
- First keys: where the importer writes bone `rotate`, `translate`, `scale`, `shear`
  (`:3888-4045`), slot `attachment` (`:4095-4158`), slot colour (`:4161-4248`) and draw
  order (`:4403`), a track whose first key is later than 0 gets a stepped key at 0. Its
  value is what a Spine key of no change converts to (rotate 0, translate 0 0, scale
  1 1, shear 0 0), the slot's setup attachment or null, its setup colour, the setup
  draw order.
- Bone length: `BoneData` gets `length` (`skeleton.hpp:60-65`); the bone parser reads
  the optional member and refuses a negative or non-finite one;
  `build_bone_tip_local_vectors` (`skeleton.cpp:27-52`) returns (`length`, 0) when it is
  above 0; the importer writes Spine's `length` when it is above 0.
- One diagnostic each, through `append_import_diagnostic` (`:129`), for a slot track
  `rgba` or `rgba2`, a deform under `attachments`, a bone track `translatex`,
  `translatey`, `scalex`, `scaley`, `shearx` or `sheary`, and a bone `inherit` track.

**New tests in `rig_rule_tests.cpp`** (all but the guards fail today)

- A slot with an empty setup attachment and one attachment in the default skin is
  empty after `set_to_setup_pose`; a key at time 0 shows it.
- The same slot with one attachment in skin `a`: empty with `a` active too.
- A slot whose setup attachment exists only in skin `a` is empty without `a` and shown
  with it; with skins `a` and `b` both holding the name, the later one supplies it.
- Two slots use one attachment name, the first only in skin `a`, the second in the
  default skin. Without `a` the first slot is empty; a key with that name on the first
  slot shows its own art, not the second slot's.
- A bone at (10, 0), its `source` bone at (4, 0), a transform constraint with no
  offset: with `translateMix` -1 the bone ends at (16, 0), which is `2 * bone - source`;
  with 2 at (-2, 0); with all four mixes 0 it stays. Today the file does not load.
- A project edit with translate mix -1 validates, saves and loads as -1; one that is
  not finite is refused. `edit_transform_constraint` with only `rotate_mix`, on a
  constraint whose translate mix is -1, leaves the -1.
- A bone with `length` 50 whose farthest child sits at (30, 40) has the tip (50, 0);
  without `length` it is (30, 40), as today; `length` -1 does not load. The value
  survives `.mskl` to `.mbin` and back, and a project export.
- Guards that pass today and must keep passing: `mage` replaces `arm_l` by its only
  attachment `mage_arm_l`; a key naming an attachment of a non-active skin shows it; a
  key that hides a slot, then `set_skin`, then `apply_animation` leaves it hidden; a
  path constraint's `translateMix` of -1 is still refused.

**New tests in `spine_import_smoke.cpp`** (all fail today)

- An imported region attachment has the new `uvs`; a `.atlas` with `rotate: 45` is
  refused.
- `assets/spine-examples/spineboy/spineboy-pro.json`: `shoulder` imports as rotate 0,
  translate -1, scale 0, shear 0 and `aim-head-transform` as four zeros;
  `tank-pro.json` `wheel-big-transform` as 1, 0, 0, 0.
- Inline: `mixY` 0.5 beside `mixX` 1 imports translate 1 with one warning; a constraint
  written with the 3.8 names imports as today.
- A 4.2 bone with `"inherit": "onlyTranslation"` imports with that mode; one with
  `"transform"` still does.
- Transform constraints `a` with `order` 1 and `b` with `order` 0 are written `b`, `a`;
  two with the same `order` keep the file's order. The same for IK.
- A 4.x rotate key 0 at time 0, the next 10 at time 1, curve `[0.8, 2, 0.2, 9]`: the
  curve imports as `[0.8, 0.2, 0.2, 0.9]`, not swapped. In `goblins-pro.json`, `walk`,
  `right-upper-leg`, the key at 0.7333 (34.87, next 58.69 at 0.8667) with
  `[0.795, 37.71, 0.867, 58.69]` imports as `[0.4625, 0.1192, 1, 1]`.
- A bone rotate track whose first key is at 0.5 has a stepped key at 0 with no rotation
  before it; in `goblins-pro.json`, `walk`, the slot `eyes` has a null attachment key
  at 0. A track whose first key is at 0 gets no extra key.
- A Spine bone with `length` imports with it.
- One diagnostic each for `rgba`, a deform under `attachments`, `translatex` and a bone
  `inherit` track.

No existing test changes for skins, quad `uvs` and mixes: nothing in the suite pins
today's behaviour there (measured). For the five import faults that is not measured: an
assertion on `spine_import_sample` that changes must follow from one of the rules above.

**Acceptance with the lead's tools:** build `posed.cpp` against the new runtime library,
convert the five examples, then `python3 pose_check.py ./posed <dir prefix>`. Expected:
goblins 9 of 9, owl 49 of 49, tank 17 of 17; raptor and spineboy within 2 units in the
setup pose.

## Milestone C — after both are merged

- `tools/tests/test_marrow_cli.py`: emptying `arm_l`'s setup attachment in the copy
  removes the arm from the render (byte-identical today).
- Convert the five examples from `assets/spine-examples/` again with `spine_to_marrow`,
  render the setup poses and compare with `spine_ref.py`; the planner's numbers under
  "Measured" are the least to reach. Goblins needs `skins=["goblin"]`: without a skin
  only the dagger, shield and spear of the default skin are drawn, as in Spine.
- The inline quads in `src/editor/shell_smoke_ffd.cpp:362`, `:376` get the new `uvs`;
  nothing asserts them.
- Docs: `format-spec.md` regions (`:588-608`), mesh `uvs` (`:158`) and `skins` (`:135`)
  get the rules above, the transform mixes too, and its bone section the `length`.
  `cli.md:121-125` is replaced by one sentence: Spine files converted before this
  change have to be converted again, and PSD bundles made before it imported again as
  new ones. `fixtures.md` follows the fixture edits and states the PSD record order
  (`:176-183`). `known-limitations.md` loses L-E17 to L-E19 and L-G1 (count at
  `:178-180`, G 5 to 4) and gains the rows below. The evidence for the record order
  goes into `docs/agent-notes/`.
- A PSD in Photoshop's order with nested groups and a translucent layer, imported and
  rendered, equals its flattened picture (`make_psd.py`, `psd_cli.cpp`, `compare.py`).

## Found, not in this plan

Spine import, from the lead's comparison of the five examples:

- **Dropped with only a diagnostic:** IK, transform, path and physics constraint keys
  (`spine_import.cpp:4498`), all physics constraints and the tank's path constraint.
- **Dropped without a message until this plan adds one:** the slot colours `rgba`, `rgb`,
  `alpha`, `rgba2` and `rgb2`, `deform` and `sequence` keys under `attachments`,
  separate-axis tracks (`translatex`, `scaley`, ...), bone `inherit` keys. Of a slot only
  `attachment` and `color` are read. An animation with a top-level `deform`, as Spine
  before 4 wrote it, makes the importer refuse the file.
- **x and y curves that differ are joined into one:** 470 keys (266 in raptor, 204 in
  spineboy). The plain mean was up to 137 units off in raptor's jump. Weighted by the
  square of each axis's way, which costs nothing, it is 98; pixels clearly off in
  spineboy's jump go from 47 to 23 %, in raptor's walk from 5.9 to 1.9 %. Only keys in
  between, or two curves in the format, would make it exact.
- **A transform constraint adds its offset in world axes and mixes local rotation,
  scale and shear;** Spine turns the offset with the target bone and mixes world
  values. Spineboy's back shoulder, measured against its parent, is 15 to 30 units off in
  idle, walk and run and up to 53 in death. A constraint with `local` or `relative` makes
  the importer refuse the whole file.
- **The order across constraint kinds** is lost: Marrow evaluates path, transform, IK,
  physics.
- **A curve between two keys of equal value becomes linear** (`:809-811`), because
  Marrow stores control values relative to the value range. Not measured.
- **Stripped whitespace (`offsets:`)** needs the original size and offset in `.matl`,
  the loader, the C struct and `mesh_uv`, and region quads cut to the packed rectangle
  so they do not sample their neighbours. Not a few lines. None of the five example
  atlases uses it. Today the key is skipped without a message.

Runtime and PSD:

- **Attachment keys reach non-active skins** (decision above).
- **A dark line around untrimmed art with linear filtering.** The packed page holds
  black in its transparent pixels, and linear filtering mixes it into the edge (1.5 % of
  the pixels of the trim check, 0.0 % with nearest filtering or a trimmed atlas).
- **IK uses approximate angles** (`fast_atan2f` and the like, at most 0.005 radians off).
  That is the whole difference that remains in the setup poses of raptor and spineboy,
  about 1 unit. When the first of two bones is much shorter than the second, its angle
  can be 8 degrees off (10 and 67 units, a random rig). With exact functions all of
  these are exact.
- **The curve table has 64 steps,** so a curve that starts or ends vertically is off for
  the first or last 1/63 of its time: up to 9 degrees in spineboy's `idle-turn`.
- **Not a fault:** when a transform constraint acts on a sheared or mirrored bone and a
  later one moves its parent, Spine 4.2 (`Bone.updateAppliedTransform`) shrinks the bone's
  y axis by the cosine of the shear, and turns a mirrored bone back. Marrow keeps both.
- **PSD layer opacity, clipping, blend modes and layer effects are not read.**
  `clipping-grouped.psd` differs from its flattened picture in 99 % of its pixels for
  that reason.
- **A PSD with a layer mask is refused as a whole,** with an error that does not name the
  mask: its channel is decoded with the size of the layer. True before this plan too.
- **Broken files:** 9,652 randomly broken PSD, Spine, atlas, `.mskl`, `.mbin` and `.matl`
  files read with ASan and UBSan found five faults (L-E32). All five happen in the code
  before this plan too, with the same files.
- **No file written by Photoshop is checked in.** The record order rests on the byte
  check of the synthesiser and the evidence note.

## Progress

- A: done in a copy and reviewed. 0 wrong of 96 random PSD trees and of 64 turned
  regions; the trimmed atlas draws the source images at 0.0 %. The importer's result
  (`populate_result_metadata`) held the old group positions as well and is corrected.
  When a group whose bone has keys is hidden in Photoshop, the reviewed re-import is
  refused with the bone's name and changes no file, the same as for a deleted group;
  without keys it is committed and the project opens (six cases).
- B: done and reviewed. Goblins, owl and tank match Spine in all 75 poses. Two changes
  came out of its random checks:
  - The curve that x and y share is weighted (see "Found").
  - A constraint kept its last result when its own inputs had not changed, although an
    earlier constraint had moved a bone it reads. `skeleton_constraints.cpp` now tracks the
    bones that earlier constraints moved, and a skin change drops all kept results. Against
    a solver that keeps nothing, 13,600 of 896,100 bone poses of 853 rigs with linked
    constraints were wrong before, up to 310 units; now all are bitwise equal. The five
    examples and the fixtures were not affected. The solver's speed is the same within 2 %
    (`marrow_benchmark`, optimized).
- C: done. In the merged copy: a build from scratch without warnings, the suite (34)
  passes, and the setup poses of all five examples have 0.0 % of their pixels clearly off.
  New random input: 0 wrong of 336 turned regions, 576 PSD trees and 448 rigs with skins,
  3 of 660 posed skeletons off by about 3 units. With exact angle functions, a finer curve
  table and Marrow's own rule for sheared and mirrored bones (three entries under "Found")
  0 of 13,470 are wrong.
  `docs/agent-notes/psd-record-order.md` holds the evidence for the record order.
- In the project since 2026-12-25. Its own `build/`: no warnings, the suite
  (34) passes, and the drawing, editing and MCP checks give the same results. The editor
  window was not opened; its smoke tests run without one.
