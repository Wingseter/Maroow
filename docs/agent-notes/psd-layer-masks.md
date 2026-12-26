# PSD layer masks

What a PSD stores of the masks of its layers and groups, which of it the importer
(`src/editor/psd_import.cpp`) applies, what it refuses, and how we know.

**A layer is imported as Photoshop shows it under its masks, to within rounding, or the
file is refused with the name of the layer or group and what to do in Photoshop.** An
import has no way to show a warning, so it approximates nothing silently. Whatever is not
imported anyway does not matter: a hidden layer or group, a layer without a visible pixel.

Adobe's [Photoshop File Formats Specification](https://www.adobe.com/devnet-apps/photoshop/fileformatashtml/)
(November 2019) lists the fields under "Layer mask / adjustment layer data". Where files
say something else, or more, this page says so. Its counts are from the 642 PSD files of
psd-tools; where the files come from is at the end.

## What a PSD holds

**The mask block of a layer record.** 506 records have one, of 20 bytes (478), 28 (14),
36 (6), 40 (4), 48 (1) or 56 (3).

| Part | Bytes | Present |
| --- | --- | --- |
| rectangle (top, left, bottom, right), default colour, flags | 16 + 1 + 1 | always |
| the "real" user mask: flags, default colour, rectangle | 1 + 1 + 16 | when the record also lists channel -3 (13 of 13). A block of 36 bytes without that channel holds parameters there (`mask-parameters-no-real-channel.psd`) |
| parameters: one byte that says which follow, then user density (1 byte, bit 0), user feather (8 byte double, bit 1), vector density (1 byte, bit 2), vector feather (double, bit 3) | 1 + up to 18 | when bit 4 of the flags is set |
| padding | | up to the length of the block |

The specification puts the parameters before the real user mask. In files they follow it.

The rectangle is in canvas coordinates. The default colour, 0 in 339 records and 255 in
167, is the value of the mask everywhere outside it. The flags:

| Bit | Meaning | Records |
| --- | --- | --- |
| 0 | not linked to the layer; no effect on where the mask lies (below) | 2 |
| 1 | switched off | 1 |
| 2 | inverted, "obsolete" in the specification | 0 |
| 3 | "from other data": Photoshop drew channel -2 from a vector mask | 83, in 36 files |
| 4 | has parameters | 34, in 24 files |

**The channels.** They hold a mask without its feather and without its density.

- Without bit 3, channel -2 is the user mask, the one that is painted.
- With it, channel -2 is the vector mask, already multiplied by the user mask if there is
  one that is switched on. Channel -3 is then the user mask alone.

A vector mask is also there as a path, in the key `vmsk` or `vsms`. The header record of a
group, the one with its name, carries the mask of the group (8 records in 6 files).

**What Photoshop shows:** `alpha x lift(V, dV) x lift(U, dU)` with
`lift(m, d) = 255 - (255 - m) x d / 255`, where V and U are the vector and the user mask
and dV and dU their densities. A feather blurs the mask first.

## Which channel is applied

One, and never both, because channel -2 is the product already. A mask that is switched
off, or empty and white, is no mask, and its density and feather do not count. In the table,
a mask has a density when that is below 100 %.

| Channel -2 | Record | User mask | Applied | With the density of | Refused for a density when |
| --- | --- | --- | --- | --- | --- |
| user mask | any | yes | -2 | the user mask | there is a vector mask with a density |
| user mask | any | no | nothing | | the same |
| drawn from a vector mask | pixel layer, group, or fill layer whose pixels do not hold the vector mask | no | -2 | the vector mask | never |
| the same | the same | yes | -2, both masks | none | either mask has a density |
| the same | fill layer whose pixels hold it | no | nothing | | the vector mask has a density |
| the same | the same | yes | -3 | the user mask | the vector mask has a density |

A mask is sampled at each pixel of a layer, so it may lie partly or wholly outside the
layer or the canvas. The layer keeps its rectangle. If its masks leave nothing of it, it is
skipped as an empty layer is: no slot, no bone, and no part in the bounds of its groups. For
a reimport a changed mask is a change of pixels only (L-E16), and a layer of which nothing is
left is missing.

The mask of a group is multiplied into every shown layer below it, and nested groups
multiply. That is what Photoshop shows, except where the mask is partial and two layers of
the group overlap (L-E39 in [known-limitations.md](known-limitations.md)).

### A fill layer may hold its vector mask in its pixels

A fill or shape layer has the key `SoCo`, `GdFl`, `PtFl` or `vscg`. Photoshop cuts the
pixels of such a layer by its vector mask before it stores them. Applying channel -2 again
would square the soft edge. ImageReady stored the full rectangle instead, and without
channel -2 the shape is lost.

The importer looks at the pixels. **They hold the vector mask unless they show something
where it hides everything.** Where the vector mask is 0, the alpha is at most 1 in all 46
fill layers of psd-tools with bit 3 (and in 38 more among the test files of ag-psd, psd.js
and psd.rb), and 255 in all 74 of the four files that name Adobe ImageReady 8.0 as their
writer. A stroke is part of both, the pixels and channel -2. The pixels of a pixel layer
never hold it: 0 of the 32 in psd-tools whose vector mask hides something.

With a user mask as well, the vector mask has to be told from the product: where channel -2
is 0, the vector mask is below `255 / user mask`. Where the user mask is 0 the file does not
say, and without a density nothing shows there anyway.

### A vector mask may be there only as a path

Without "Maximize Compatibility", Photoshop writes the path and no channel. The importer
draws no paths, so it refuses such a layer or group by name. `psd_compat.psd` and
`psd_nocompat.psd` of oov/psd are the same document, saved both ways: the pixels of all
eight layers are identical, and without the vector mask three of them would be wrong by more
than 8 levels in 61 %, 80 % and 68 % of their pixels.

Three kinds of path do not matter: of a fill layer, whose pixels are cut by it (in 267 of
psd-tools without a stroke, the alpha is nowhere above 8 outside the box of the path); of a
mask that is switched off; and an empty one that starts out filled, which hides nothing.

### Bit 0 only says that the mask is not linked

The specification calls it "position relative to layer". It is the chain between layer and
mask in the panel, and the rectangle is in canvas coordinates either way:

- The specification says of the key `lmgm`, which tells how effects treat the mask: "This
  behavior was previously tied to the link status flag for the layer mask. (An unlinked mask
  acted like a flag value of 1, a linked mask like 0)." So a 0 has to be written only where
  the mask is not linked. Of the 506 records, the two with bit 0 have the key, with a 0, and
  no other has it.
- The PSD plugin of Paint.NET notes: "The PositionVsLayer flag is documented to indicate a
  position relative to the layer, but Photoshop treats the position as absolute." GIMP, Krita
  and psd-tools place the mask so too. Of the programs looked at, only ImageMagick follows
  the wording.

Both records are groups, whose rectangle starts at 0, 0, where the two readings agree. No
file with an unlinked mask on a layer elsewhere was at hand (L-B19).

## What is refused, and why

- **A feather.** It needs a blur. A Gaussian with sigma equal to the feather comes within
  4.5 levels of Photoshop (feathers of 4, 21 and 48 pixels). Left out, 8 %, 42 % and 82 % of
  the pixels are off by more than 8 levels.
- **A density that belongs to one of two masks** when the file holds only their product, or
  when the pixels hold the vector mask: it cannot be taken out again.
- **An inverted mask.** No file shows whether the default colour is inverted too.
- **A vector mask that is there only as a path**, as above.
- **Damage.** A layer or mask that claims more pixels than its data can hold is refused before
  memory is reserved for it: `2 + w x h` bytes for raw data, `2 + h x (2 + 2 x ceil(w / 128))`
  for PackBits. So is one with an edge more than 2^24 pixels from the origin.

Two habits of other programs are no damage: Photopea pads a packed channel to an even length
and counts the byte, and ibisPaint declares no bytes at all for the channels of a record
without pixels.

## Measured

On 2026-12-26. "Before" is commit `b129301`.

| What | Before | Now |
| --- | --- | --- |
| Files of psd-tools imported, of 642 | 416 | 487 |
| Refused because of a mask | 87, none naming it | 18 by name: 17 for a feather, 1 for a density |
| Imported with a mask ignored that changes a layer | 15 | none: 12 with the mask, 3 refused for a feather |
| Layer `body` of the fixture claiming 30,000 x 30,000 pixels | 4.3 GB, 0.8 s | 2 MB, 0.01 s, refused by name |
| `blend-modes/rgb-blend-modes.psd`, 108 layers | 0.99 to 1.06 s | 0.99 to 1.12 s |

The other 404 files that were imported before give the same layers, byte for byte.

The largest difference between the imported layers, laid over each other, and the flattened
picture that is stored in the file, in levels of 255:

| File | What it has | Largest |
| --- | --- | --- |
| `psd_compat.psd` (oov/psd) | eight layers: user mask, vector mask, both, and each of them switched off | 1.8 |
| `mask-density-layermask.psd` | a user density | 0.5 |
| `mask-density-vectormask.psd`, `mask-vector-density.psd` | a vector density | 0.0 |
| `masks3.psd` | a user mask on a group | 1.2 |
| `vector-mask3.psd` | a group with both masks | 0.0 |
| `mask-disabled.psd`, `mask.psd`, `mask-index.psd` | a mask that is switched off; plain ones | 0.0, 0.5, 0.0 |
| `masks2.psd` | a shape layer with both masks | 0.5 in the shape, 40 in a text layer without a mask |
| `photopea.psd`, `ibispaint.psd` (oov/psd) | files of those programs | 1.4, 0.5 |

Drawn with `marrow render`, the largest difference is 2.0 in `psd_compat.psd`, 1.0 in
`masks3.psd`, `photopea.psd` and `ibispaint.psd`, the text layer in `masks2.psd`, and 0.0 in
the others. Of the 83 files of psd-tools that are read newly or differently, 18 hold nothing
else that the importer does not read, and 16 of these are within 1.0. The other two are
`masks2.psd` and `opacity-fill.psd`, which has a fill opacity (L-E28).

The four files of ImageReady also have effects and blend modes, which the importer does not
read. 30.7 % (`Button Factory`), 11.0 % (`Stone Ridge`), 3.6 % (`SWF Banner`) and 30.5 %
(`Weather`) of their pixels are off by more than 8 levels. It would be 90 % to 100 % if every
fill layer were taken for one of Photoshop's.

## How to repeat this

The tests need no file: `marrow_psd_import_smoke` writes its own PSDs with every case of this
page in it (`validate_layer_masks`); see [validation.md](validation.md). It does not show that
Photoshop writes such files, so a change to the rules needs real ones. None is checked in.

- psd-tools, `tests/psd_files/` at commit `7f9218b53a80e4b704b0c8ecea2630afac80f261`
  (github.com/psd-tools/psd-tools, MIT licence).
- oov/psd, `testdata/` at commit `a5d50ec0acac8b2f47d16ead6a1190a0352f2299`
  (github.com/oov/psd, MIT licence). `psd_compat.psd` is the best single file to start with.
- `Button Factory.psd`, `Stone Ridge.psd`, `SWF Banner.psd` and `Weather.psd` of ImageReady,
  attached to issue 21673 of github.com/storytold/photocraft.

The checks, each a script of 20 to 170 lines around `import_psd_to_runtime_bundle`:

- **Against the flattened picture:** lay the extracted layers over each other from the last to
  the first on white, and compare with the picture at the end of the file.
- **Through the renderer:** `marrow render` with one pixel for each canvas pixel over white,
  against the same picture. It adds the atlas and the placement.
- **Old against new:** import every file with both versions; list what is newly imported,
  newly refused or different in its layer images, and look at each difference.
- **What the format holds:** read the records with a small reader of its own and count blocks,
  flags and channels; for fill layers with bit 3, the largest alpha where channel -2 is 0 and
  channel -3 is not.
- **Random documents:** invent layers and groups with a vector and a user mask, each on or off
  and with a density; compute what Photoshop shows from the formula above; write the file as
  Photoshop or ImageReady would; compare. 9,813 documents in 60 s, none off by more than 0.94
  levels, every refusal for a named reason.
- **Damaged files:** seven small files, which hold a mask of each kind, raw and packed, padded
  channels and channels without bytes, with every single byte behind the file header set to up
  to 15 other values, and cut off at every length; and real files with random damage. All under
  ASan and UBSan: 71,649 and 872 files, no report. Without them, 1,690 real files with random
  damage took at most 33 MB each.
- **Whether the tests notice:** change one rule of the importer at a time and run the smoke
  test. 77 changes, all noticed.
