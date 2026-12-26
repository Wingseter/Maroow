# PSD layer masks (L-E29) and the PSD part of L-E32

**Goal:** a PSD with layer masks imports, and each imported layer shows what Photoshop
shows of it: its mask, and the mask of every group around it, are applied to its
transparency. Where the file does not let the import reproduce Photoshop (a feathered
mask, some mask densities) the file is refused with the name of the layer and what to do
in Photoshop. A broken file can no longer make the import reserve gigabytes for a layer
or a mask.

One milestone, one Worker. It changes `src/editor/psd_import.cpp`,
`src/samples/psd_import_smoke.cpp` and four files under `docs/agent-notes/`, ends with
build and `ctest` green, and can be merged alone. No public header, no CMake file and no
file of another job changes. Do not commit unless asked.

**Not in it:** opacity, blend modes, clipping, effects (L-E28). Fill layers that have no
pixels of their own. A blur for feathered masks. Drawing a vector mask from its path.
Cropping a masked layer to what it shows. A channel for import warnings. Checking a file
of psd-tools into the repository.

Everything below was measured at `b129301` on the test files of psd-tools
(`tests/psd_files/`, commit `7f9218b`, MIT, 642 `.psd`; every writer named in them is
Photoshop, CS3 to 28.0; the same source as `docs/agent-notes/psd-record-order.md`).
"Level" means one step of 0 to 255. "Flattened picture" is the picture Photoshop stores
at the end of a file.

## What the code does today (checked)

- `parse_layer_records` reads the length of the mask block and skips it (`skip_bytes`).
- It then decodes **every** channel of the record with the layer's width and height
  (`decode_channel`) and keeps only ids 0, 1, 2 and -1. A mask channel (id -2) has the
  size of the mask, so its data does not fit: 87 files are refused with `PSD RLE row did
  not expand to the expected width.` (40), `PSD layer channel length did not match its
  declared size.` (35), `PSD file ended unexpectedly.` (7) or `PSD RLE literal run
  exceeded the encoded row.` (5). None names the mask or the layer.
- When the mask happens to have the layer's size, the file imports and the mask is
  **ignored without a word**: in 15 files that changes the picture. `mask-index.psd`
  then differs from its flattened picture in 23.4 % of its pixels, by up to 255 levels.
- `parse_layer_records` reserves `width * height * 4` bytes for a layer
  (`layer.rgba8.assign`) before it reads any of its data, and `decode_channel` reserves
  `width * height` more. A copy of the fixture whose layer `body` claims 30,000 x 30,000
  pixels takes 2.5 to 3.9 GB and 0.7 to 2.3 s before it is refused (L-E32).
- `parse_psd_document` walks the records from the top (they were reversed), keeps the
  open groups in `active_groups`, and skips a layer that is hidden, empty or
  `is_fully_transparent`. A group's header record is met before the group's layers.
- `make_boolean_value` and `checked_add` are called by nothing (`-Wall` says so).
- No test and no document depends on the text of the importer's low-level errors.

## What a PSD holds (the rules, from the specification and from files)

**The mask block of a layer record**, as files hold it. Sizes seen in 506 records: 0, 20
(478), 28 (14), 36 (6), 40 (4), 48 (1), 56 (3).

| Part | Bytes | Present |
| --- | --- | --- |
| rectangle (top, left, bottom, right), default colour, flags | 16 + 1 + 1 | always |
| "real" user mask: flags, default colour, rectangle | 1 + 1 + 16 | exactly when the record also lists channel -3 (13 of 13 records; a 36 byte block without -3 holds parameters only: `mask-parameters-no-real-channel.psd`) |
| parameters: one byte that says which follow, then user density (1 byte, bit 0), user feather (8 byte double, bit 1), vector density (1 byte, bit 2), vector feather (double, bit 3) | 1 + up to 18 | when flags bit 4 is set |
| padding | to the block's length | |

Adobe's specification lists the parameters before the real mask; files hold them after
it. In a 20 byte block the two "padding" bytes are the parameter byte and one density
(`01 40` is user density 64).

**Flags:** bit 0 position relative to the layer (2 records, both group headers), bit 1
disabled (1), bit 2 invert, "obsolete" in the specification (0), bit 3 "from other data"
(83 records in 36 files), bit 4 has parameters (34 in 24 files). **Default colour** is
the value of the mask outside its rectangle: 0 in 339 records, 255 in 167.

**The channels.** Photoshop stores a mask without its feather and without its density.

- Without "from other data", channel -2 is the user (pixel) mask.
- With it, channel -2 is the vector mask as Photoshop drew it, **multiplied by the user
  mask** when there is one that is switched on. Channel -3 is then the user mask alone.
- A shape or fill layer (key `SoCo`, `GdFl`, `PtFl` or `vscg`) has its vector mask in
  the alpha of its pixels already: 46 of 46 such records, 0 of 33 pixel layers
 . Applying -2 to it again squares the soft edge: up to 40 levels
  wrong in `masks2.psd`.
- A vector mask stored only as a path (`vmsk` or `vsms` and no mask block): 435 records
  in 96 files. 417 are shape layers whose alpha holds the shape, 17 are fill layers
  without pixels, 1 is a pixel layer whose alpha holds the shape. Nothing to apply.

**What Photoshop shows:** alpha x lift(V, dV) x lift(U, dU), with
lift(m, d) = 255 - (255 - m) * d / 255, V and U the vector and user mask, dV and dU
their densities. A feather blurs the mask first, close to a Gaussian with sigma equal to
the feather radius. Confirmed by the flattened pictures, see Measured.

**Groups:** the header record of a group (the one with the name) carries the group's
mask: 8 records in 6 files. Photoshop masks the picture of the whole group.

## Measured

| What | Today (`b129301`) | With the prototype |
| --- | --- | --- |
| psd-tools files imported, of 642 | 416 | 487 |
| refused because of a mask | 87 | 18 (17 feather, 1 density), each naming the layer |
| imported with a mask ignored that changes the picture | 15 | 0 (12 now with the mask applied, 3 now refused for a feather) |
| files imported before whose layers are the same bytes | | 404 of 416; the other 12 are the row above |
| crashes or sanitizer reports (ASan, UBSan) over the 642 | | 0 |
| `mask-density-layermask.psd` against its flattened picture, largest difference | refused | 0.5 |
| `mask-density-vectormask.psd`, `mask-vector-density.psd` | refused | 0.0, 0.0 |
| `masks3.psd` (group mask) | refused | 1.2 |
| `vector-mask3.psd` (group with -2 and -3) | refused | 0.0 |
| `mask-disabled.psd`, `mask.psd` | refused | 0.0, 0.5 |
| `mask-index.psd` | 255, 23.4 % of pixels off | 0.0 |
| `masks2.psd` (shape layer with -2 and -3) | refused | 0.5 in the shape; 40 in 0.6 % of the pixels, all in its text layer, which has no mask |
| layer `body` of the fixture claiming 30,000 x 30,000 pixels | 2.5 to 3.9 GB, 0.7 to 2.3 s | 2 MB, 0.01 s, refused by name |
| the same, each channel also claiming 4 GB of data | 3.7 GB | 2 MB, refused by name |
| randomly broken copies of 8 files, 30 to 40 s | 2 to 4 of about 3,650 take over 10 s; the largest import takes 4.6 to 5.6 GB | no crash, no sanitizer report, none over 10 s in 2,144 (ASan, UBSan); without sanitizers 1,902 files, the largest import takes 34 MB |
| import time, `rgb-blend-modes.psd`, 108 layers | 1.09 s | 1.09 to 1.11 s |
| `marrow_psd_import_smoke`, existing cases | pass | pass unchanged, 1.5 s, 9 MB |

Further:

- Of the 83 files that are read newly or differently, 18 have nothing else that the
  importer does not read. 16 of them are within 1.0 level of their flattened picture;
  the other two are `masks2.psd` (its text layer) and `opacity-fill.psd` (fill opacity,
  L-E28).
- Through the atlas packer and `marrow render` (one pixel for each canvas pixel, over
  white): 0.0 for `mask-density-layermask`, `mask-density-vectormask`, `vector-mask3`,
  `mask`, `mask-index`; 1.0 for `masks3`; `masks2` as above.
- The formula for two masks with densities, tried in Python on
  `mask-density-layervectormask.psd`: 0.9 levels. It needs V, which the file holds only
  multiplied by U, so the import refuses that file (decision 4).
- Feather: a Gaussian with sigma equal to the feather is at most 4.5 levels from the
  flattened picture for feathers of 4, 21 and 48 px.
  Ignoring the feather leaves 8.1 %, 41.6 % and 82 % of the pixels more than 8 levels
  off (mean 4.7, 24 and 50.5 levels).
- The importer against the rule: 1,078 random documents with nested and hidden groups
  and masks of every kind in this plan on layers and groups, raw and PackBits; every
  imported layer equals the rule byte for byte (3,689 more on
  earlier builds of the same rule).
- The new tests: 19 of 19 single changes that break one rule make them fail. On `b129301` they fail at the first case.
- Cropping masked layers to what they show would save 7 % of their area in these files
  (201 layers).

## Decisions

| # | Decision | Reason |
| --- | --- | --- |
| 1 | **Exact or refused.** A mask is applied so that the layer equals Photoshop's within rounding, or the file is refused with the layer's name and what to do. Nothing is approximated silently | `PsdImportResult` has no channel for warnings, and adding one reaches `src/editor/agent_*` (job mcp). The fix in Photoshop is one step. A soft edge that silently imports hard is found late, in the rig. Question 1 for the owner; refusing is planned |
| 2 | Read the mask block as files hold it (table above): the real mask is present exactly when the record lists channel -3, the parameters follow it | 640 files read with this rule, none against it. The specification's order misreads the blocks that have both parts |
| 3 | Apply **one** channel, chosen by the six rows below | Channel -2 is already the product of both masks; applying -2 and -3 gave 51 and 64 levels of error. Fill layers hold the vector mask in their alpha |
| 4 | A density is applied where the applied channel is the one mask it belongs to: `value = 255 - ((255 - value) * density + 127) / 255`. Otherwise the file is refused: both masks on one pixel layer with any density below 255, and a vector density on a fill layer or on a record without "from other data" | lift does not distribute over the product in -2, and V cannot be recovered where U is 0. The applied cases measure 0.0 to 0.5 levels |
| 5 | **A feather is refused; no blur is built.** | A blur needs the mask beyond the layer, a bound on the kernel's work and its own tests, for a result that is still 4.5 levels off. Ignoring it is 8 % to 82 % of the pixels wrong. Rare in cut-out art, and "Apply Layer Mask" fixes the file |
| 6 | A mask that is switched off (flags bit 1) or empty and white (empty rectangle, default 255) is no mask: not applied, and its feather and density do not matter | `mask-disabled.psd`: 0.0. Photoshop writes an empty white -3 beside a lone vector mask, with a user feather in `clipping-mask2.psd` |
| 7 | "Position relative to layer" (bit 0) adds the layer's top left corner to the mask's rectangle | The specification's wording. Both records that have it are group headers at 0, 0, so no file can confirm or refute it (Not checked) |
| 8 | An applied mask with the invert flag (bit 2) is refused by name | "Obsolete" in the specification, in 0 of 506 masks; Photoshop stores an inverted mask as inverted values. No file shows whether the default colour would be inverted too |
| 9 | A group's mask is multiplied into every shown layer below it; nested groups multiply. `GroupRecord` gets a pointer to the mask of its header record | The rig draws the layers one by one, so there is no picture of the group to mask. Exact where the mask is 0 or 255 and where one layer is hit; see L-E39 below for the rest |
| 10 | No canvas-sized planes: for each pixel of a layer the mask is sampled (its value inside its rectangle, the default colour outside) and `alpha = (alpha * value + 127) / 255` | A mask partly or wholly outside the layer or the canvas, an empty rectangle and a far-away one need no special case and no memory |
| 11 | A layer keeps its rectangle. A layer of which its masks leave nothing is skipped like an empty one: no slot, no bone, not counted for its group's bounds | Smallest, and a mask edit then moves no region and no bone. Cropping would save 7 % here. The skip is what `is_fully_transparent` does today |
| 12 | The masks of hidden layers and of hidden groups are neither applied nor refused | Nothing of them is imported |
| 13 | **Bounds, for layers and masks in one check:** `decode_channel` gets the channel's declared length and refuses a size that this much data, or the rest of the file, cannot hold, before it reserves anything. Raw: `2 + w*h`. PackBits: `2 + h * (2 + 2 * ceil(w / 128))`. `rgba8` is reserved when the first colour channel has been read. Coordinates beyond +-2^24 are refused | One check closes the PSD sentence of L-E32 and covers masks. It is not an absolute cap: PackBits stores 128 equal values in 2 bytes, so a file can still expand to about 300 times its size, as a blank layer legitimately does |
| 14 | Channels that are not applied (-3 on a pixel layer, anything unknown) are skipped by their declared length, not decoded | They have their own sizes; decoding them with the layer's size is today's defect |
| 15 | Reimport: nothing changes in `psd_reimport_plan.cpp`. Identity is group path and layer name, the digest is the `identity=change;` list; a mask touches neither. A mask edit is a pixel-only edit (L-E16: not stale). A mask that hides a whole layer makes it `Missing`, like a deleted layer | Read in `build_identity` and `psd_plan_digest`; the two plan cases below pass |
| 16 | Tests synthesise their PSDs; the real files stay outside the repository and are used for acceptance | Same pattern as the record order. A checked-in file needs licence bookkeeping, and the synthesiser's reading of the block is what the acceptance run on real files checks |
| 17 | Every channel error starts with `PSD layer '<name>': ` or `PSD layer '<name>', mask: `. The tests compare whole messages | The brief asks for the layer and the reason; the text is new, so nothing else depends on it |

**The six rows** (`resolve_mask`). "User mask" is the block's own mask without "from
other data", else its real part; it "exists" when the record has it and it is neither
switched off nor empty and white.

| "From other data" | Layer | User mask exists | Applied | Density used | Refused for a density when |
| --- | --- | --- | --- | --- | --- |
| no | any | yes | -2 | user | vector density < 255 |
| no | any | no | nothing | | vector density < 255 |
| yes | pixel or group | no | -2 (vector mask) | vector | never |
| yes | pixel or group | yes | -2 (product) | none | either density < 255 |
| yes | fill | no | nothing (alpha holds it) | | vector density < 255 |
| yes | fill | yes | -3 (user mask) | user | vector density < 255 |

In every row the file is refused for a feather when the vector feather is above 0, or
the user mask exists and its feather is above 0. The applied channel is then dropped if
its own flags say switched off or it is empty and white; its invert and relative flags
are the ones read.

## The work

A prototype of the change was made and tested before the work began. The list below is what the
plan asked for; what the importer does now is in `docs/agent-notes/psd-layer-masks.md`.

### `src/editor/psd_import.cpp`

- Constants: channel ids -2 and -3, the five flag bits, `kPsdMaxCoordinate = 1 << 24`.
- `MaskPlacement` (rectangle, default colour, flags), `MaskBlock` (present, mask,
  has_real, real, the two densities and two feathers), `LayerMask` (channel, 0 for
  nothing; top, left, width, height; default colour; density; `refusal`; `values`).
  `LayerRecord` gains `fill_layer` and `mask`. `GroupRecord` gains
  `const LayerMask* mask`.
- `read_u8`, `read_f64`, `read_rectangle`, `coordinates_in_range`.
- `read_mask_block(cursor, has_real_channel, &block)`: length 0 is no block; below 20 or
  past the file is `PSD layer mask data had an unexpected size.`; reads the parts of the
  table (the real part only if the block has 36 bytes); a read past the block is
  `PSD layer mask data overran its block.`; ends at the block's end whatever it read.
- `resolve_mask(block, &layer)`: the six rows. Sets `layer->mask`, or
  `layer->mask.refusal` to one of

  - `PSD layer 'X' has a mask with a feather, which the import does not reproduce. Set the feather to 0 or apply the mask in Photoshop, then import again.`
  - `PSD layer 'X' has a mask with a density below 100 % that the import cannot reproduce. Set the density to 100 % or apply the mask in Photoshop, then import again.`
  - `PSD layer 'X' has a mask that is marked as inverted, an old flag that the import does not read. Apply the mask in Photoshop, then import again.`

  with `group` in place of `layer` for a header record. Returns
  `PSD layer 'X' has a mask outside the supported coordinates.` at once, because such a
  file is broken whether or not the layer is shown.
- `apply_mask(mask, layer, &rgba8)`: decision 10 with the density of decision 4.
- `decode_channel(cursor, width, height, data_length, &bytes)`: refuses a compression
  other than 0 and 1 first, then decision 13 with
  `the channel data is too short for its W x H pixels.`
- `parse_layer_records`: finds out from the channel list whether -3 is listed, calls
  `read_mask_block` where it skipped; sets `fill_layer` on the four keys; after the name
  refuses `PSD layer 'X' lies outside the supported coordinates.` and calls
  `resolve_mask`. In the channel loop: a channel that is neither a colour nor the applied
  mask is skipped by `data_length`; the applied mask is decoded with the mask's size into
  `mask.values`; `rgba8` is reserved at the first decoded colour channel; decode errors
  get the prefix of decision 17. After the loop:
  `PSD layer 'X' has a mask but not the channel that holds it.`
- `parse_psd_document`: at the header of a shown group return its `refusal` if set, and
  store `group.mask`. For a shown layer with pixels: return its `refusal` if set; copy
  `rgba8`; apply its own mask, then that of every group in `active_groups`; then the
  `is_fully_transparent` test on the result; move the result into the imported layer.
- Delete `make_boolean_value`, `checked_add` and `checked_multiply` (the last loses its
  two callers) and with them the two "overflowed size_t" messages. The file then
  compiles without a warning under `-Wall -Wextra`.

### `src/samples/psd_import_smoke.cpp`

Synthesiser (`mar188`): `SynthMask` (rectangle, default colour, flags, `values`,
`parameters`, optional `real`), `SynthLayer::mask` and `SynthLayer::fill`;
`push_layer_record` writes the channels -2 and -3, the mask block in the layout above and
a `SoCo` key; `push_mask_channels`; `write_synthetic_psd` takes `group_masks` by group
name and writes a mask's data after the layer's. A file without masks is written byte
for byte as before (the existing cases pass unchanged).

**New tests, all failing today** — `validate_layer_masks`, called from `main` in its own
`ScratchRoot`, on a 16 x 16 canvas with one 4 x 4 layer at (4, 4). Each compares the
extracted layer image with `detail::write_rgba_png` of the expected alphas, as
`validate_layer_overlap` does.

1. User mask of 2 x 2 inside the layer, default 0: its four values, 0 around them.
2. Default 255 and a rectangle that starts outside layer and canvas.
3. Empty rectangle, default 255: opaque. Empty rectangle, default 0: the layer is not
   imported and the other layer is.
4. Switched off: opaque. Relative: counted from the layer's corner.
5. User density 128 on values 0 and 255: 127 and 255. Vector density 64: 191 and 255.
6. Pixel layer with -2 and -3: only -2 counts. The same on a fill layer: only -3. A fill
   layer with -2 alone: opaque.
7. Group `g` (mask 128 left of x = 8) around group `h` (shown above y = 8): a layer
   outside, one in `g`, one in `h` with both masks multiplied, one in `h` that nothing
   is left of; three layers imported, and the bone report shows that the hidden one
   moves no bone.
8. Refused, whole message: feather on a layer; density on a layer with both masks;
   vector density on a fill layer; invert; feather on a group (`PSD group 'g' …`).
9. Not refused: the feather of a user mask that is empty and white; of one that is
   switched off; of a hidden layer; a feather of 0.
10. A mask of 30,000 x 30,000 with four bytes of data; the layer itself at that size;
    the same with 4 GB declared for each channel; a layer edge at 2^30. Each refused by
    whole message. The run stays at 9 MB, which is how to see that nothing was reserved.

In `validate_mar188_reimport_planning`, after Q1: the fixture tree with a mask that
leaves part of `torso|body` plans three `Updated` rows; with a mask that leaves nothing,
`torso|body -> Missing`.

**Existing assertions that change:** none. What changes for files, not tests: 12 files
that imported with their mask ignored now import with it; 3 that imported with a
feathered mask ignored are refused; channel errors gain the layer's name.

### Documents

- `docs/agent-notes/psd-layer-masks.md`, new, in the manner of `psd-record-order.md`:
  the section "What a PSD holds" above with its counts, the six rows, what is refused
  and why, the Measured table, and how to repeat the checks (the tools below, the
  psd-tools commit). Add its row to `docs/agent-notes/README.md`.
- `docs/agent-notes/validation.md`, "PSD import and reimport": one bullet for the mask
  cases, same command as the other smoke bullets.
- `docs/agent-notes/known-limitations.md` (numbers are the next free ones at `b129301`):
  - L-E29: delete the row; say in the count paragraph that it is closed.
  - L-E32: replace its last sentence by "A PSD layer or mask can no longer claim more
    pixels than its data holds; PackBits still lets a file expand to about 300 times its
    size, as a blank layer does." Touch nothing else in that row: the rest belongs to
    the runtime.
  - L-E16: add "A changed mask is such an edit."
  - L-E38: masks with a feather, and the densities of decision 4, are refused by name;
    a Gaussian with sigma equal to the feather would be within 4.5 levels.
  - L-E39: a group's mask is multiplied into each of its layers. Where the mask m is
    partial and two layers of the group overlap, the lower one shows through by
    m x (1 - m) x (its colour - what lies behind the group), at most a quarter of that
    difference. Derived, not measured: the one psd-tools file with such a place
    (`adjustment_nested_composition_1.psd`, 395 pixels) also has adjustment layers.
  - L-E40: a fill layer without pixels of its own is skipped without a message, with or
    without a mask: 24 shown records in psd-tools.
  - L-B19: the relative flag is read as the specification says and was seen only on
    group headers at 0, 0; the invert flag was never seen.
  - L-I22: a masked layer keeps its rectangle, so what the mask hides takes atlas space
    (7 % of the area of masked layers in psd-tools).
  - The count: 117 rows, B 19, E 36, I 22.

### Acceptance

1. `cmake --build build -j 3` and `ctest --test-dir build --output-on-failure` green.
   `ctest -R marrow.psd_import_smoke` alone covers this job.
2. With small programs around the importer, described in `docs/agent-notes/psd-layer-masks.md`
   ("How to repeat this"): every file against its flattened picture (the numbers of the Measured
   table, none larger), the old importer against the new one (487 imported, 404 the same, 12
   different, 3 newly refused, no crash), random documents against the rule (0 wrong), broken
   files under ASan and UBSan (0 faults, a largest import below 100 MB), one changed rule at a
   time (every change noticed), and `marrow render` (0.0 to 1.0, `masks2.psd` 40.0).

## Decided without an answer of the owner

A mask with a feather, or with a density the file does not let the import apply, **refuses the
file with the layer's name and the fix**. The other way, importing it with a hard edge and saying
nothing, would be found late, in the rig. There is no way to show a warning today. 18 psd-tools
files are refused this way; 71 that were refused for their masks import.

## Found, not in this plan

- Fill layers without pixels are skipped silently (L-E40). `masks/2.psd` loses its
  layer `ellipse2` this way; its two other layers match psd-tools' own pictures exactly.
- `PsdImportResult` cannot carry a warning. With one, question 1 could be answered
  "import and warn".
- The atlas of an import is packed with `trim = false`; turning trimming on would crop
  masked layers and everything else, and is a change to placement for every import.
- Three psd-tools files without layers (`0layers_tblocks.psd`, `history.psd`,
  `slices.psd`) are refused with `PSD layer image data exceeded the layer info
  section.`, before and after.
- `masks_2.psd` of psd-tools stores a blank white flattened picture; it is no oracle.

## Not checked

- The relative flag on a layer that is not at 0, 0, and the invert flag: no file.
- Soft group masks over overlapping layers against Photoshop (L-E39): derived only.
- `GdFl` and `PtFl` layers with "from other data": the 46 fill records were not split
  by key.
- What "switched off" in the block's own flags means beside "from other data": no file.
  The plan then applies nothing and still refuses a vector feather.
- Windows and Linux compilers.
- No Photoshop was run; every statement about Photoshop comes from the files it wrote.

## Progress

- Done in a copy and reviewed, 2026-12-26. The rules as they are now, with the evidence, are in
  `docs/agent-notes/psd-layer-masks.md`. They differ from this plan in four points:
  - **Decision 7 was wrong.** Bit 0 is the link between mask and layer. The rectangle is in canvas
    coordinates either way.
  - **A fill layer is judged by its pixels** (rows 5 and 6). ImageReady stored the full rectangle,
    not the shape: 74 shapes in four files came in uncut.
  - **A vector mask that is there only as a path refuses the file** (new). Files saved without
    "Maximize Compatibility" have no channel for it, and the plan's rules imported such a layer
    uncut without a word.
  - Density and feather of a vector mask that is not there do not count.
- Also new: files of Photopea and ibisPaint, which were refused as damaged, import.
- Checked twice, by the Worker and in the review, with separate tools: the 642 files of psd-tools
  against their flattened pictures; 9,813 random documents against the rule, none off by more than
  0.94 levels; 71,649 systematically and 3,368 randomly damaged files under ASan and UBSan, no
  report and at most 33 MB; 77 single changes of a rule, all noticed by the smoke test.
